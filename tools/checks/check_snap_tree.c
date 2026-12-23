/* The search through UI Automation with deterministic providers: no window of another
 * program is asked. */
#include "overlay/snap_tree.c"

extern void check(bool ok, const char *message);

enum { ELEMENTS = 24, ROOT = 0 };

typedef struct {
    IUIAutomationElement iface;
    int refs, parent, asked;
    RECT bounds;
    BOOL offscreen, control;
    CONTROLTYPEID type;
    HWND window;
    bool bad_bounds;
} Element;

typedef struct {
    IUIAutomationElementArray iface;
    int refs, count, items[ELEMENTS];
} Array;

static Element elements[ELEMENTS];
static Array array;
static IUIAutomation2 automation;
static SnapTree tree;
static Request request;
static int calls, root_calls, disturb_at;

static Element *element_of(IUIAutomationElement *self)
{
    return (Element *)self;
}

static ULONG STDMETHODCALLTYPE release_element(IUIAutomationElement *self)
{
    return (ULONG)--element_of(self)->refs;
}

static HRESULT STDMETHODCALLTYPE bounds_of(IUIAutomationElement *self, RECT *out)
{
    *out = element_of(self)->bounds;
    return element_of(self)->bad_bounds ? E_FAIL : S_OK;
}

static HRESULT STDMETHODCALLTYPE offscreen_of(IUIAutomationElement *self, BOOL *out)
{
    *out = element_of(self)->offscreen;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE control_of(IUIAutomationElement *self, BOOL *out)
{
    *out = element_of(self)->control;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE type_of(IUIAutomationElement *self, CONTROLTYPEID *out)
{
    *out = element_of(self)->type;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE window_of(IUIAutomationElement *self, UIA_HWND *out)
{
    *out = (UIA_HWND)element_of(self)->window;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE children_of(IUIAutomationElement *self, enum TreeScope scope,
                                             IUIAutomationCondition *condition, IUIAutomationCacheRequest *cache,
                                             IUIAutomationElementArray **out)
{
    (void)scope;
    (void)condition;
    (void)cache;
    element_of(self)->asked++;
    if (++calls == disturb_at)
        tree.pending = true; /* the mouse moved meanwhile */
    array.count = 0;
    array.refs++;
    for (int i = 0; i < ELEMENTS; i++)
        if (elements[i].parent == element_of(self) - elements)
            array.items[array.count++] = i;
    *out = &array.iface;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE release_array(IUIAutomationElementArray *self)
{
    (void)self;
    return (ULONG)--array.refs;
}

static HRESULT STDMETHODCALLTYPE array_length(IUIAutomationElementArray *self, int *out)
{
    (void)self;
    *out = array.count;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE array_element(IUIAutomationElementArray *self, int index, IUIAutomationElement **out)
{
    (void)self;
    Element *e = &elements[array.items[index]];
    e->refs++;
    *out = &e->iface;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE root_at(IUIAutomation2 *self, UIA_HWND hwnd, IUIAutomationElement **out)
{
    (void)self;
    (void)hwnd;
    root_calls++;
    elements[ROOT].refs++;
    *out = &elements[ROOT].iface;
    return S_OK;
}

static IUIAutomationElementVtbl element_vtable = {.Release = release_element,
                                                  .get_CachedBoundingRectangle = bounds_of,
                                                  .get_CachedIsOffscreen = offscreen_of,
                                                  .get_CachedIsControlElement = control_of,
                                                  .get_CachedControlType = type_of,
                                                  .get_CachedNativeWindowHandle = window_of,
                                                  .FindAllBuildCache = children_of};
static IUIAutomationElementArrayVtbl array_vtable = {
    .Release = release_array, .get_Length = array_length, .GetElement = array_element};
static IUIAutomation2Vtbl automation_vtable = {.ElementFromHandle = root_at};

static void reset(void)
{
    memset(elements, 0, sizeof elements);
    memset(&tree, 0, sizeof tree);
    memset(&array, 0, sizeof array);
    array.iface.lpVtbl = &array_vtable;
    automation.lpVtbl = &automation_vtable;
    tree.active = true;
    tree.version = 1;
    tree.provider.automation = &automation;
    request = (Request){NULL, {-1920, 100, -900, 1000}, {-1700, 300}, 0, 1};
    calls = root_calls = disturb_at = 0;
    for (int i = 0; i < ELEMENTS; i++) {
        elements[i].iface.lpVtbl = &element_vtable;
        elements[i].parent = -1;
        elements[i].control = TRUE;
        elements[i].type = UIA_PaneControlTypeId;
    }
}

static void put(int i, int parent, RECT bounds, CONTROLTYPEID type)
{
    elements[i].parent = parent;
    elements[i].bounds = bounds;
    elements[i].type = type;
}

/* A page thirteen levels below its window, each level a little smaller, a button in the last
 * and another next to it. */
enum { LEVELS = 13, BUTTON = LEVELS + 1, SECOND };
static const RECT kButton = {-1710, 290, -1690, 310}, kSecond = {-1680, 290, -1660, 310};

static void page(void)
{
    reset();
    for (int i = 1; i <= LEVELS; i++)
        put(i, i - 1, (RECT){-1900 + i * 10, 110 + i * 5, -1000 - i * 10, 900 - i * 5}, UIA_GroupControlTypeId);
    put(BUTTON, LEVELS, kButton, UIA_ButtonControlTypeId);
    put(SECOND, LEVELS, kSecond, UIA_ButtonControlTypeId);
}

static bool known(const RECT *r, bool container)
{
    int root = tree_root(&tree, &request);
    publish(&tree, &request, root);
    for (int i = 0; i < SNAP_CACHE && !rect_empty(&tree.found[i].rc); i++)
        if (rect_eq(&tree.found[i].rc, r))
            return tree.found[i].container == container;
    return false;
}

static bool finds(const RECT *r)
{
    return known(r, false) || known(r, true);
}

static void done(void)
{
    tree_forget(&tree);
    bool ok = !array.refs;
    for (int i = 0; i < ELEMENTS; i++)
        ok &= !elements[i].refs;
    check(ok, "all returned COM references are released");
}

static void depth_and_memory(void)
{
    page();
    check(!search_elements(&tree, &request) && known(&kButton, false) && known(&kSecond, false),
          "a deep button is reached, its neighbour is known too");
    check(known(&elements[5].bounds, true), "what only holds others is known as a container");
    check(root_calls == 1 && elements[LEVELS].asked == 1 && elements[BUTTON].asked == 1 && !elements[SECOND].asked,
          "only what is under the point is asked, once");
    request.point = (POINT){-1670, 300};
    int before = calls;
    search_elements(&tree, &request);
    check(calls == before + 1 && elements[SECOND].asked == 1, "the next place asks only what is new there");
    request.version = ++tree.version; /* another window and back */
    search_elements(&tree, &request);
    check(calls == before + 1 && root_calls == 1 && tree.told == request.version,
          "a window come back to is told again without a question");
    done();

    page();
    disturb_at = 4;
    search_elements(&tree, &request);
    check(calls == 4 && known(&elements[4].bounds, true), "a newer place interrupts the search and keeps what is known");
    tree.pending = false;
    search_elements(&tree, &request);
    bool once = finds(&kButton);
    for (int i = 0; i <= BUTTON; i++)
        once &= elements[i].asked == 1;
    check(once && root_calls == 1, "an interrupted search goes on where it was");
    done();

    page();
    tree.version++;
    search_elements(&tree, &request);
    check(!calls, "a search for an earlier window asks nothing");
    done();
}

static void late_page(void)
{
    page();
    put(20, ROOT, (RECT){-1900, 110, -1000, 990}, UIA_PaneControlTypeId);
    put(21, 20, (RECT){0}, UIA_DocumentControlTypeId); /* as a browser has it at first */
    elements[1].parent = -1;
    check(search_elements(&tree, &request) && !finds(&kButton), "a page without elements yet is to be asked again");
    elements[21].bounds = (RECT){-1900, 110, -1000, 990};
    for (int i = 0; i < tree.count; i++)
        tree.nodes[i].late = false; /* as next_request after its wait */
    check(search_elements(&tree, &request), "a page in place but empty as well");
    elements[1].parent = 21;
    for (int i = 0; i < tree.count; i++)
        tree.nodes[i].late = false;
    check(!search_elements(&tree, &request) && known(&kButton, false), "its elements are found when they arrive");
    int copies = 0;
    for (int i = 0; i < tree.count; i++)
        copies += tree.nodes[i].type == UIA_DocumentControlTypeId;
    check(copies == 1, "asking again does not repeat what is known");
    done();

    reset();
    put(1, ROOT, (RECT){-1900, 110, -1000, 990}, UIA_DocumentControlTypeId);
    int turns = 0;
    while (search_elements(&tree, &request) && turns < 100) {
        turns++;
        for (int i = 0; i < tree.count; i++)
            tree.nodes[i].late = false;
    }
    check(turns == LATE_TRIES, "an empty page is not asked forever");
    done();
}

static void filters(HINSTANCE inst)
{
    const RECT stale = {-1920, 100, -1200, 700}, visible = {-1890, 150, -1010, 960}, inner = {-1750, 280, -1650, 320};
    HWND hidden = CreateWindowW(L"STATIC", NULL, WS_POPUP, 0, 0, 10, 10, NULL, NULL, inst, NULL);
    check(hidden != NULL, "a hidden window");
    reset();
    put(1, ROOT, stale, UIA_PaneControlTypeId);
    elements[1].window = hidden;
    put(2, 1, inner, UIA_ButtonControlTypeId);
    put(3, ROOT, visible, UIA_PaneControlTypeId);
    search_elements(&tree, &request);
    check(!finds(&stale) && !finds(&inner) && !elements[1].asked, "a hidden child window and what is in it are left out");
    check(finds(&visible), "the visible one next to it is not");
    done();
    if (hidden)
        DestroyWindow(hidden);

    reset();
    put(1, ROOT, visible, UIA_PaneControlTypeId);
    elements[1].offscreen = TRUE;
    put(2, ROOT, inner, UIA_TextControlTypeId);
    search_elements(&tree, &request);
    check(!finds(&visible) && !finds(&inner) && !elements[2].asked, "neither what is offscreen nor text");
    done();

    reset();
    put(1, ROOT, visible, UIA_GroupControlTypeId);
    elements[1].control = FALSE;
    put(2, 1, inner, UIA_ButtonControlTypeId);
    put(3, 1, stale, UIA_ButtonControlTypeId);
    elements[3].bad_bounds = true;
    search_elements(&tree, &request);
    check(!finds(&visible) && finds(&inner) && !finds(&stale), "a layout element is entered but not offered");
    done();

    reset();
    put(1, ROOT, (RECT){0}, UIA_PaneControlTypeId);
    put(2, 1, inner, UIA_ButtonControlTypeId);
    search_elements(&tree, &request);
    check(finds(&inner), "what has no rectangle is entered as well");
    done();

    reset();
    put(1, ROOT, (RECT){-3000, 0, 0, 2000}, UIA_PaneControlTypeId);
    put(2, 1, inner, UIA_GroupControlTypeId);
    put(3, 2, inner, UIA_ButtonControlTypeId);
    search_elements(&tree, &request);
    check(finds(&request.bounds), "elements are cut to their window");
    check(known(&inner, false), "a button that fills its container is no container");
    done();
}

void check_snap_tree(HINSTANCE inst)
{
    depth_and_memory();
    late_page();
    filters(inst);
}
