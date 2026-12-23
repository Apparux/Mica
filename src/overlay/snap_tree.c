/* What UI Automation knows of the windows under the mouse, asked on a thread of its own:
 * asking takes as long as the program asked likes, so neither a mouse move, the capture
 * nor its end ever waits for it.
 *
 * The screen is frozen, so an element is asked for its children once and the answer is
 * kept. A search goes on below what is under the mouse until nothing there is left to
 * ask; a newer place interrupts it between two calls and loses nothing. A browser needs
 * dozens of calls of several milliseconds to get from its window to a button in a page:
 * beginning at the window each time, within a limit, would never arrive there.
 *
 * UI Automation is not asked for the element at a point: that is the overlay itself. */
#include "overlay/snap_internal.h"
#include <uiautomationclient.h>
#include <dwmapi.h>

#define TIMEOUT 200       /* ms a program has for an answer */
#define TREE_NODES 4096   /* elements kept, of all windows together */
#define TREE_SPARE 1024   /* room a search should have; without it everything is forgotten first */
#define TREE_CHILDREN 512 /* of one element; after that only those under the mouse */
#define TREE_ROOTS 16
#define LATE_WAIT 150 /* ms until a page that was still empty is asked again */
#define LATE_TRIES 16

typedef struct {
    HWND target;
    RECT bounds;
    POINT point;
    DWORD pid;
    uint64_t version; /* counts the targets: a search for an earlier one is dropped */
} Request;

typedef struct {
    IUIAutomationElement *element; /* NULL: nothing more to ask it */
    RECT rc;
    CONTROLTYPEID type;
    int parent;
    uint8_t root, tries;
    bool kept, late; /* can be selected; to be asked again later */
} Node;

typedef struct {
    HWND target;
    DWORD pid;
    RECT bounds;
} Root;

typedef struct {
    IUIAutomation2 *automation;
    IUIAutomationCacheRequest *cache;
    IUIAutomationCondition *all;
    void(WINAPI *leave)(void); /* CoUninitialize, once the thread is in its apartment */
} Provider;

struct SnapTree {
    LONG refs; /* the capture's and the thread's */
    HWND overlay;
    HANDLE wake;
    SRWLOCK lock; /* for what both threads use: */
    bool active, pending, ready;
    Request request;
    uint64_t version;
    int nresult;
    SnapBox result[SNAP_CACHE];
    /* the thread only */
    Provider provider;
    bool changed;  /* something the capture was not told */
    uint64_t told; /* the version it was told last */
    int nroot, count;
    Root roots[TREE_ROOTS];
    SnapBox found[SNAP_CACHE];
    Node nodes[TREE_NODES];
};

/* as collect_windows (ov_base.S) measures a window */
static bool window_bounds(HWND target, RECT *bounds)
{
    return SUCCEEDED(DwmGetWindowAttribute(target, DWMWA_EXTENDED_FRAME_BOUNDS, bounds, sizeof *bounds)) ||
           GetWindowRect(target, bounds);
}

/* The window is still there, the same one, where the capture saw it. */
static bool valid_target(const Request *r)
{
    DWORD pid = 0;
    RECT bounds;
    return IsWindow(r->target) && IsWindowVisible(r->target) && !IsIconic(r->target) &&
           GetWindowThreadProcessId(r->target, &pid) && pid == r->pid && window_bounds(r->target, &bounds) &&
           rect_eq(&bounds, &r->bounds);
}

/* Nothing newer is asked for. */
static bool undisturbed(SnapTree *t, const Request *r)
{
    AcquireSRWLockShared(&t->lock);
    bool go_on = t->active && !t->pending && t->version == r->version;
    ReleaseSRWLockShared(&t->lock);
    return go_on;
}

/* ---- the tree ---- */

static bool component_type(CONTROLTYPEID type)
{
    return type != UIA_TextControlTypeId && type != UIA_ToolTipControlTypeId && type != UIA_SeparatorControlTypeId;
}

/* Types with nothing below them that one would select: a call each saved. */
static bool has_inside(CONTROLTYPEID type)
{
    return component_type(type) && type != UIA_ImageControlTypeId && type != UIA_EditControlTypeId &&
           type != UIA_ScrollBarControlTypeId && type != UIA_ThumbControlTypeId && type != UIA_SliderControlTypeId &&
           type != UIA_ProgressBarControlTypeId;
}

/* Types that only hold others. Nothing need be painted where they end. */
static bool container_type(CONTROLTYPEID type)
{
    return type == UIA_GroupControlTypeId || type == UIA_PaneControlTypeId || type == UIA_CustomControlTypeId ||
           type == UIA_DocumentControlTypeId;
}

static void node_done(Node *node)
{
    if (node->element)
        IUIAutomationElement_Release(node->element);
    node->element = NULL;
    node->late = false;
}

static void tree_forget(SnapTree *t)
{
    for (int i = 0; i < t->count; i++)
        node_done(&t->nodes[i]);
    t->count = t->nroot = 0;
}

/* The index of the request's window among the roots, -1 without one. */
static int tree_root(SnapTree *t, const Request *r)
{
    bool room = t->count <= TREE_NODES - TREE_SPARE;
    for (int i = 0; room && i < t->nroot; i++) {
        const Root *root = &t->roots[i];
        if (root->target == r->target && root->pid == r->pid && rect_eq(&root->bounds, &r->bounds))
            return i;
    }
    if (!room || t->nroot == TREE_ROOTS)
        tree_forget(t);
    IUIAutomationElement *element = NULL;
    if (FAILED(IUIAutomation2_ElementFromHandle(t->provider.automation, r->target, &element)) || !element)
        return -1;
    t->nodes[t->count++] = (Node){.element = element, .rc = r->bounds, .type = UIA_WindowControlTypeId,
                                  .parent = -1, .root = (uint8_t)t->nroot};
    t->roots[t->nroot] = (Root){r->target, r->pid, r->bounds};
    return t->nroot++;
}

/* A child of the node at parent, whose cached properties say if it joins the tree.
 * again: the parent was asked before, the child may be known. */
static bool read_child(SnapTree *t, int parent, IUIAutomationElement *e, bool again, Node *node)
{
    BOOL offscreen = FALSE, control = FALSE;
    UIA_HWND window = NULL;
    *node = (Node){.element = e, .parent = parent, .root = t->nodes[parent].root};
    if (FAILED(IUIAutomationElement_get_CachedBoundingRectangle(e, &node->rc)) ||
        FAILED(IUIAutomationElement_get_CachedIsOffscreen(e, &offscreen)) || offscreen ||
        FAILED(IUIAutomationElement_get_CachedControlType(e, &node->type)))
        return false;
    /* A browser lists hidden windows of its other pages among the visible one's, where they
     * once were or without their parent's offset, and calls none of them offscreen. */
    if (SUCCEEDED(IUIAutomationElement_get_CachedNativeWindowHandle(e, &window)) && window &&
        !IsWindowVisible((HWND)window))
        return false;
    bool empty = rect_empty(&node->rc);
    if (empty && node->type == UIA_DocumentControlTypeId) {
        t->nodes[parent].late = true; /* a page's elements are only made once somebody asks */
        return false;
    }
    node->kept = !empty && component_type(node->type) &&
                 SUCCEEDED(IUIAutomationElement_get_CachedIsControlElement(e, &control)) && control;
    for (int i = parent + 1; again && i < t->count; i++)
        if (t->nodes[i].parent == parent && t->nodes[i].type == node->type && rect_eq(&t->nodes[i].rc, &node->rc))
            return false;
    return node->kept || has_inside(node->type);
}

/* The children of one element, in one call which brings everything read here. */
static void tree_open(SnapTree *t, int index, POINT point)
{
    Node *node = &t->nodes[index];
    IUIAutomationElementArray *children = NULL;
    int length = 0;
    bool again = node->tries > 0;
    node->late = false;
    if (SUCCEEDED(IUIAutomationElement_FindAllBuildCache(node->element, TreeScope_Children, t->provider.all,
                                                        t->provider.cache, &children)) &&
        children) {
        IUIAutomationElementArray_get_Length(children, &length);
        for (int i = 0; i < length; i++) {
            IUIAutomationElement *e = NULL;
            Node child;
            if (FAILED(IUIAutomationElementArray_GetElement(children, i, &e)) || !e)
                continue;
            if (!read_child(t, index, e, again, &child) || t->count == TREE_NODES ||
                (i >= TREE_CHILDREN && !rect_has(&child.rc, point.x, point.y))) {
                IUIAutomationElement_Release(e);
                continue;
            }
            if (!has_inside(child.type))
                node_done(&child);
            t->nodes[t->count++] = child;
            t->changed |= child.kept;
        }
        IUIAutomationElementArray_Release(children);
        node->late |= !length && node->type == UIA_DocumentControlTypeId;
    }
    if (!node->late || ++node->tries > LATE_TRIES)
        node_done(node);
}

/* The newest element of this window still to be asked, usually the deepest. shapeless:
 * one without a rectangle, which is structure, not something hidden; otherwise one
 * under the point. */
static int tree_next(const SnapTree *t, int root, POINT point, bool shapeless)
{
    for (int i = t->count - 1; i >= 0; i--) {
        const Node *node = &t->nodes[i];
        if (node->element && !node->late && node->root == root &&
            (shapeless ? rect_empty(&node->rc) : rect_has(&node->rc, point.x, point.y)))
            return i;
    }
    return -1;
}

/* ---- the thread ---- */

static void add_box(SnapTree *t, int *n, const Node *node)
{
    const RECT r = rect_isect(node->rc, t->roots[node->root].bounds);
    const bool container = container_type(node->type);
    if (rect_empty(&r))
        return;
    for (int i = 0; i < *n; i++)
        if (rect_eq(&t->found[i].rc, &r)) {
            t->found[i].container &= container;
            return;
        }
    if (*n < SNAP_CACHE)
        t->found[(*n)++] = (SnapBox){.rc = r, .container = container};
}

/* What is known of the window is the result, if it is still the one asked about and as
 * it was: what is under the point, then the latest of the rest. The capture is told. */
static void publish(SnapTree *t, const Request *r, int root)
{
    int n = 0;
    for (int under = 1; under >= 0; under--)
        for (int i = t->count - 1; i >= 0; i--) {
            const Node *node = &t->nodes[i];
            if (node->kept && node->root == root && rect_has(&node->rc, r->point.x, r->point.y) == under)
                add_box(t, &n, node);
        }
    bool valid = valid_target(r);
    AcquireSRWLockExclusive(&t->lock);
    bool current = valid && t->active && t->version == r->version;
    if (current) {
        memcpy(t->result, t->found, (size_t)n * sizeof *t->result);
        t->nresult = n;
        t->ready = true;
    }
    ReleaseSRWLockExclusive(&t->lock);
    t->told = r->version;
    t->changed = false;
    if (current)
        PostMessageW(t->overlay, WM_APP_SNAP_READY, 0, 0);
}

/* A window with more elements than a result holds: the point decides which are in it. */
static bool crowded(const SnapTree *t, int root)
{
    int n = 0;
    for (int i = 0; i < t->count; i++)
        n += t->nodes[i].kept && t->nodes[i].root == root;
    return n > SNAP_CACHE;
}

/* true: something under the point is to be asked again after LATE_WAIT. */
static bool search_elements(SnapTree *t, const Request *r)
{
    int root = tree_root(t, r);
    if (root < 0)
        return false;
    t->changed = t->told != r->version || crowded(t, root);
    while (undisturbed(t, r)) {
        int next = tree_next(t, root, r->point, false);
        if (next < 0) {
            if (t->changed)
                publish(t, r, root); /* the rest rarely adds anything */
            next = tree_next(t, root, r->point, true);
        }
        if (next < 0)
            break;
        tree_open(t, next, r->point);
    }
    if (t->changed)
        publish(t, r, root);
    for (int i = 0; i < t->count; i++) {
        const Node *node = &t->nodes[i];
        if (node->late && node->root == root && rect_has(&node->rc, r->point.x, r->point.y))
            return true;
    }
    return false;
}

/* UI Automation for this thread, in an apartment of its own kind (multithreaded: it
 * has no message loop). ole32 is loaded once, when first needed, and stays, like image.S's. */
static bool provider_open(Provider *p)
{
    typedef HRESULT(WINAPI *PFN_CoInitializeEx)(void *, DWORD);
    typedef HRESULT(WINAPI *PFN_CoCreateInstance)(REFCLSID, IUnknown *, DWORD, REFIID, void **);
    typedef void(WINAPI *PFN_CoUninitialize)(void);
    static const PROPERTYID kRead[] = {UIA_BoundingRectanglePropertyId, UIA_ControlTypePropertyId,
                                       UIA_IsControlElementPropertyId, UIA_IsOffscreenPropertyId,
                                       UIA_NativeWindowHandlePropertyId};
    HMODULE ole = GetModuleHandleW(L"ole32.dll");
    if (!ole)
        ole = LoadLibraryW(L"ole32.dll");
    PFN_CoInitializeEx init = ole ? (PFN_CoInitializeEx)(void *)GetProcAddress(ole, "CoInitializeEx") : NULL;
    PFN_CoCreateInstance create = ole ? (PFN_CoCreateInstance)(void *)GetProcAddress(ole, "CoCreateInstance") : NULL;
    PFN_CoUninitialize leave = ole ? (PFN_CoUninitialize)(void *)GetProcAddress(ole, "CoUninitialize") : NULL;
    if (!init || !create || !leave || FAILED(init(NULL, COINIT_MULTITHREADED)))
        return false;
    p->leave = leave;
    if (FAILED(create(&CLSID_CUIAutomation8, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAutomation2, (void **)&p->automation)) ||
        FAILED(IUIAutomation2_put_ConnectionTimeout(p->automation, TIMEOUT)) ||
        FAILED(IUIAutomation2_put_TransactionTimeout(p->automation, TIMEOUT)) ||
        FAILED(IUIAutomation2_CreateCacheRequest(p->automation, &p->cache)) ||
        FAILED(IUIAutomation2_CreateTrueCondition(p->automation, &p->all)))
        return false;
    for (int i = 0; i < COUNTOF(kRead); i++)
        if (FAILED(IUIAutomationCacheRequest_AddProperty(p->cache, kRead[i])))
            return false;
    return SUCCEEDED(IUIAutomationCacheRequest_put_TreeScope(p->cache, TreeScope_Element)) &&
           SUCCEEDED(IUIAutomationCacheRequest_put_TreeFilter(p->cache, p->all)) &&
           SUCCEEDED(IUIAutomationCacheRequest_put_AutomationElementMode(p->cache, AutomationElementMode_Full));
}

/* What this thread made is given back; uiautomationcore.dll stays, with threads of its own. */
static void provider_close(Provider *p)
{
    if (p->all)
        IUIAutomationCondition_Release(p->all);
    if (p->cache)
        IUIAutomationCacheRequest_Release(p->cache);
    if (p->automation)
        IUIAutomation2_Release(p->automation);
    if (p->leave)
        p->leave();
}

/* The newest request, into r. late: after LATE_WAIT without one, the same once more, and
 * what was late is to be asked again. false: the capture has no more use for this. */
static bool next_request(SnapTree *t, Request *r, bool late)
{
    for (;;) {
        AcquireSRWLockExclusive(&t->lock);
        bool active = t->active, take = active && t->pending;
        if (take) {
            *r = t->request;
            t->pending = false;
        }
        ReleaseSRWLockExclusive(&t->lock);
        if (!active || take)
            return active;
        if (WaitForSingleObject(t->wake, late ? LATE_WAIT : INFINITE) == WAIT_TIMEOUT) {
            for (int i = 0; i < t->count; i++)
                t->nodes[i].late = false;
            return true;
        }
    }
}

static void tree_release(SnapTree *t)
{
    if (InterlockedDecrement(&t->refs))
        return;
    CloseHandle(t->wake);
    mem_free(t);
}

static DWORD WINAPI tree_worker(void *arg)
{
    SnapTree *t = arg;
    Request r;
    bool late = false;
    if (provider_open(&t->provider)) /* window and pixel detection work independently */
        while (next_request(t, &r, late))
            late = valid_target(&r) && search_elements(t, &r);
    tree_forget(t);
    provider_close(&t->provider);
    tree_release(t);
    return 0;
}

/* ---- the capture's thread ---- */

SnapTree *snap_tree_start(HWND overlay)
{
    SnapTree *t = mem_alloc(sizeof *t);
    if (!t)
        return NULL;
    t->refs = 2;
    t->active = true;
    t->overlay = overlay;
    t->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    HANDLE thread = t->wake ? CreateThread(NULL, 0, tree_worker, t, 0, NULL) : NULL;
    if (!thread) {
        if (t->wake)
            CloseHandle(t->wake);
        mem_free(t);
        return NULL;
    }
    CloseHandle(thread);
    return t;
}

bool snap_tree_ask(SnapTree *t, HWND target, const RECT *bounds, POINT point)
{
    DWORD pid = 0;
    if (target && GetWindowThreadProcessId(target, &pid) && pid == GetCurrentProcessId())
        target = NULL; /* a window of the tool's own: UI Automation would keep more threads and handles for good */
    AcquireSRWLockExclusive(&t->lock);
    Request *r = &t->request;
    bool new_target = r->target != target || r->pid != pid || !rect_eq(&r->bounds, bounds);
    bool changed = new_target || r->point.x != point.x || r->point.y != point.y, wake = false;
    if (changed) {
        if (new_target) {
            t->version++;
            t->ready = false;
        }
        *r = (Request){target, *bounds, point, pid, t->version};
        wake = target && !t->pending;
        t->pending = target != NULL;
    }
    ReleaseSRWLockExclusive(&t->lock);
    if (wake)
        SetEvent(t->wake);
    return new_target;
}

int snap_tree_take(SnapTree *t, SnapBox *out)
{
    int n = -1;
    AcquireSRWLockExclusive(&t->lock);
    if (t->ready) {
        n = t->nresult;
        memcpy(out, t->result, (size_t)n * sizeof *out);
        t->ready = false;
    }
    ReleaseSRWLockExclusive(&t->lock);
    return n;
}

void snap_tree_stop(SnapTree *t)
{
    AcquireSRWLockExclusive(&t->lock);
    t->active = false;
    ReleaseSRWLockExclusive(&t->lock);
    SetEvent(t->wake);
    tree_release(t);
}
