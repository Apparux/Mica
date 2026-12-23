/* Runs the line2para network on what shared/text/para.c prepares. */
#include "translate/line2para.h"
#include "ocr/ort.h"
#include "shared/text/para.h"

static bool ort_success(const Ort *o, OrtStatus *status)
{
    if (!status) return true;
    o->ReleaseStatus(status);
    return false;
}

static OrtSession *session(const Ort *o, OrtEnv *env, bool download, HANDLE cancel)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    static OrtSession *cached;
    AcquireSRWLockExclusive(&lock);
    if (!cached && WaitForSingleObject(cancel, 0) != WAIT_OBJECT_0) {
        BYTE *weights = ocr_paragraph_weights(download, cancel);
        OrtSessionOptions *opts = NULL;
        if (weights && ort_success(o, o->CreateSessionOptions(&opts)) &&
            ort_success(o, o->SetIntraOpNumThreads(opts, 2)) &&
            ort_success(o, o->SetSessionGraphOptimizationLevel(opts, ORT_OPTIMIZE_ALL)))
            ort_success(o, o->CreateSessionFromArray(env, weights, PARA_MODEL_SIZE, opts, &cached));
        if (opts) o->ReleaseSessionOptions(opts);
        mem_free(weights);
    }
    OrtSession *result = cached;
    ReleaseSRWLockExclusive(&lock);
    return result;
}

static bool score(OrtSession *model, const Ort *o, OrtMemoryInfo *memory, ParaWork *w)
{
    const char *inputs[] = {"node_features", "pair_index", "geometry", "style", "layout"}, *output = "logits";
    int64_t n = w->n, e = w->e, shapes[][3] = {{n, 3}, {2, e}, {e, 2, 12}, {e, 6}, {e, 7}, {e}};
    void *buffers[] = {w->node, w->index, w->geometry, w->style, w->layout, w->logits};
    OrtValue *values[6] = {0};
    bool ok = true;
    for (int i = 0; i < 6 && ok; i++) {
        int rank = i == 2 ? 3 : i == 5 ? 1 : 2;
        size_t bytes = i == 1 ? sizeof(int64_t) : sizeof(float);
        for (int d = 0; d < rank; d++)
            bytes *= shapes[i][d];
        ok = ort_success(o, o->CreateTensorWithDataAsOrtValue(memory, buffers[i], bytes, shapes[i], rank,
                                                              i == 1 ? 7 /* INT64 */ : ORT_FLOAT, &values[i]));
    }
    if (ok)
        ok = ort_success(o,
                         o->Run(model, NULL, inputs, (const OrtValue *const *)values, 5, &output, 1, &values[5]));
    for (int i = 0; i < 6; i++)
        if (values[i]) o->ReleaseValue(values[i]);
    return ok;
}

static bool cancelled(void *cancel)
{
    return WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0;
}

bool para_group(const Img *image, const OcrOut *ocr, bool download, HANDLE cancel, int *ids)
{
    ParaWork w;
    if (!para_open(&w, ocr))
        return false;
    bool ok = !w.e;
    if (w.e) {
        OrtEnv *env = NULL;
        OrtMemoryInfo *memory = NULL;
        const Ort *o = ocr_paragraph_runtime(&env, &memory);
        OrtSession *model = o ? session(o, env, download, cancel) : NULL;
        ok = model && para_inputs(&w, image, cancelled, cancel) && score(model, o, memory, &w);
    }
    if (ok)
        para_ids(&w, ids);
    para_close(&w);
    return ok;
}
