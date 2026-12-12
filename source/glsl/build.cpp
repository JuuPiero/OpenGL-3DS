// GLSL compiler driver: shader checking and vertex + fragment linking into a program container.
#include "link.h"
#include <cstdio>
#include <new>

namespace glsl {

bool checkShader(int stage, const char* src, size_t len, char** log) {
    Arena A;
    Strings S;
    Diag D;
    jmp_buf jb;
    D.jb = &jb;
    volatile bool ok = false;
    if (setjmp(jb) == 0) {
        Shader* sh = parseShader(A, S, D, (Stage)stage, src, len);
        if (stage == STAGE_FRAGMENT) {
            FsResult* fr = A.make<FsResult>();
            compileFragment(A, S, D, sh, fr);
        } else {
            // trial code generation with name-based routing (catches register / size limits)
            Vec<VaryingRoute> routes;
            defaultRoutes(A, sh, routes);
            VsResult* vr = A.make<VsResult>();
            compileVertex(A, S, D, sh, routes.data, routes.n, nullptr, 0, vr);
            free(vr->shbin);
        }
        ok = true;
    }
    A.freeAll();
    *log = D.log.take();
    return ok;
}

namespace {
struct Out {
    uint8_t* p = nullptr;
    size_t n = 0, cap = 0;
    bool ok = true;
    void put(const void* s, size_t k) {
        if (n + k > cap) {
            size_t nc = cap ? cap * 2 : 4096;
            while (nc < n + k) nc *= 2;
            uint8_t* q = (uint8_t*)realloc(p, nc);
            if (!q) { ok = false; return; }
            p = q;
            cap = nc;
        }
        memcpy(p + n, s, k);
        n += k;
    }
    void align4() { static const uint8_t z[4] = {0, 0, 0, 0}; if (n & 3) put(z, 4 - (n & 3)); }
};
}  // namespace

uint8_t* buildProgram(const char* vs, size_t vlen, const char* fs, size_t flen, const AttribBinding* bindings, int nbindings,
                      size_t* size, char** log, const char* vsFile, const char* fsFile) {
    Arena A;
    Strings S;
    Diag D;
    jmp_buf jb;
    D.jb = &jb;
    uint8_t* volatile result = nullptr;
    VsResult* volatile vr = nullptr;
    if (setjmp(jb) == 0) {
        Shader* fsh = nullptr;
        FsResult* fr = A.make<FsResult>();
        if (fs) {
            D.file = fsFile;
            fsh = parseShader(A, S, D, STAGE_FRAGMENT, fs, flen);
            compileFragment(A, S, D, fsh, fr);
        }
        D.file = vsFile;
        Shader* vsh = parseShader(A, S, D, STAGE_VERTEX, vs, vlen);
        Vec<VaryingRoute> routes;
        if (fs) routes = fr->routes;
        else defaultRoutes(A, vsh, routes);
        vr = A.make<VsResult>();
        compileVertex(A, S, D, vsh, routes.data, routes.n, bindings, nbindings, vr);

        // ------------------------------------------------------------ merged uniform table
        Vec<CtrUniform> unifs;
        Vec<const char*> names;
        auto find = [&](const char* name) -> int {
            for (int i = 0; i < names.n; i++) if (!strcmp(names[i], name)) return i;
            return -1;
        };
        for (int i = 0; i < vr->uniforms.n; i++) {
            const UniformLeaf& l = vr->uniforms[i];
            CtrUniform u;
            memset(&u, 0, sizeof(u));
            u.base = l.base; u.rows = l.rows; u.cols = l.cols;
            u.count = (uint16_t)l.count;
            u.regStride = (uint16_t)l.stride;
            u.vsReg = (int16_t)l.first;
            u.fsSlot = -1;
            unifs.push(A, u);
            names.push(A, l.name);
        }
        for (int i = 0; i < fr->uniforms.n; i++) {
            const UniformLeaf& l = fr->uniforms[i];
            int k = find(l.name);
            if (k >= 0) {
                CtrUniform& u = unifs[k];
                if (u.base != l.base || u.rows != l.rows || u.cols != l.cols || u.count != l.count)
                    D.error(0, "uniform '%s' has different types in the vertex and fragment shaders", l.name);
                u.fsSlot = (int16_t)l.first;
                continue;
            }
            CtrUniform u;
            memset(&u, 0, sizeof(u));
            u.base = l.base; u.rows = l.rows; u.cols = l.cols;
            u.count = (uint16_t)l.count;
            u.regStride = (uint16_t)l.stride;
            u.vsReg = -1;
            u.fsSlot = (int16_t)l.first;
            unifs.push(A, u);
            names.push(A, l.name);
        }
        CtrFs fsPlan = fr->fs;
        // sampler index -> uniform table index, from the plan's original indices (remapping in place
        // let a unit already moved to table index j be moved again by sampler j: two units, one texture)
        bool unitDone[4] = {false, false, false, false};
        for (int i = 0; i < fr->samplers.n; i++) {
            const UniformLeaf& l = fr->samplers[i];
            CtrUniform u;
            memset(&u, 0, sizeof(u));
            u.base = l.base; u.rows = 1; u.cols = 1; u.count = 1;
            u.vsReg = -1;
            u.fsSlot = -1;
            unifs.push(A, u);
            names.push(A, l.name);
            for (int k = 0; k < 4; k++)
                if (!unitDone[k] && fsPlan.units[k].uniform == i && fsPlan.units[k].kind) {
                    fsPlan.units[k].uniform = (int16_t)(unifs.n - 1);
                    unitDone[k] = true;
                }
        }
        if (!fs) {
            memset(&fsPlan, 0, sizeof(fsPlan));
            for (int k = 0; k < 4; k++) fsPlan.units[k].uniform = -1;
            fsPlan.alphaRefNode = -1;
        }

        // ------------------------------------------------------------ strings
        Out str;
        Vec<uint32_t> unifName, attrName;
        for (int i = 0; i < names.n; i++) { unifName.push(A, (uint32_t)str.n); str.put(names[i], strlen(names[i]) + 1); }
        for (int i = 0; i < vr->attribNames.n; i++) { attrName.push(A, (uint32_t)str.n); str.put(vr->attribNames[i], strlen(vr->attribNames[i]) + 1); }
        for (int i = 0; i < unifs.n; i++) unifs[i].name = unifName[i];
        for (int i = 0; i < vr->attribs.n; i++) vr->attribs[i].name = attrName[i];

        // ------------------------------------------------------------ container
        CtrHeader h;
        memset(&h, 0, sizeof(h));
        h.magic = CTR_MAGIC;
        h.version = CTR_VERSION;
        h.clipFixReg = vr->clipFixReg;
        h.vsInstructions = (uint32_t)vr->ninst;
        h.fsSlots = (uint32_t)fr->slots;
        h.fs = fsPlan;
        Out o;
        o.put(&h, sizeof(h));
        o.align4();
        h.shbinOff = (uint32_t)o.n;
        h.shbinSize = (uint32_t)vr->size;
        o.put(vr->shbin, vr->size);
        o.align4();
        h.nodesOff = (uint32_t)o.n;
        h.nodeCount = (uint32_t)fr->nodes.n;
        if (fr->nodes.n) o.put(fr->nodes.data, sizeof(CtrNode) * (size_t)fr->nodes.n);
        h.unifOff = (uint32_t)o.n;
        h.unifCount = (uint32_t)unifs.n;
        if (unifs.n) o.put(unifs.data, sizeof(CtrUniform) * (size_t)unifs.n);
        h.attrOff = (uint32_t)o.n;
        h.attrCount = (uint32_t)vr->attribs.n;
        if (vr->attribs.n) o.put(vr->attribs.data, sizeof(CtrAttrib) * (size_t)vr->attribs.n);
        h.strOff = (uint32_t)o.n;
        h.strSize = (uint32_t)str.n;
        if (str.n) o.put(str.p, str.n);
        o.align4();
        h.size = (uint32_t)o.n;
        free(str.p);
        if (!o.ok) D.error(0, "out of memory");
        memcpy(o.p, &h, sizeof(h));
        result = o.p;
        *size = o.n;
    }
    if (vr) free(vr->shbin);
    A.freeAll();
    *log = D.log.take();
    return result;
}

}  // namespace glsl
