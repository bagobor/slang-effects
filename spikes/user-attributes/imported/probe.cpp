#include <slang.h>
#include <slang-com-ptr.h>
#include <cstdio>
using namespace slang;
static void dumpAttrs(const char* who, unsigned n, Attribute* (*get)(void*, unsigned), void* self) {}
static void printAttr(Attribute* a) {
    printf("    [%s]", a->getName());
    for (uint32_t k = 0; k < a->getArgumentCount(); ++k) {
        int iv; float fv; size_t sz;
        if (const char* s = a->getArgumentValueString(k, &sz)) printf(" str=%.*s", (int)sz, s);
        else if (SLANG_SUCCEEDED(a->getArgumentValueInt(k, &iv))) printf(" int=%d", iv);
        else if (SLANG_SUCCEEDED(a->getArgumentValueFloat(k, &fv))) printf(" float=%g", fv);
        else printf(" ?(type %s)", a->getArgumentType(k) ? a->getArgumentType(k)->getName() : "null");
    }
    printf("\n");
}
int main() {
    Slang::ComPtr<IGlobalSession> g; createGlobalSession(g.writeRef());
    TargetDesc t{}; t.format = SLANG_SPIRV; t.profile = g->findProfile("spirv_1_5");
    SessionDesc sd{}; sd.targets = &t; sd.targetCount = 1;
    const char* paths[] = {"."}; sd.searchPaths = paths; sd.searchPathCount = 1;
    Slang::ComPtr<ISession> s; g->createSession(sd, s.writeRef());
    Slang::ComPtr<IBlob> diag;
    IModule* m = s->loadModule("probe", diag.writeRef());
    if (diag) printf("diag: %s\n", (const char*)diag->getBufferPointer());
    if (!m) return 1;
    printf("entry points defined: %d\n", m->getDefinedEntryPointCount());
    for (int e = 0; e < m->getDefinedEntryPointCount(); ++e) {
        Slang::ComPtr<IEntryPoint> ep; m->getDefinedEntryPoint(e, ep.writeRef());
        FunctionReflection* f = ep->getFunctionReflection();
        printf("  %s: %u attrs\n", f->getName(), f->getUserAttributeCount());
        for (unsigned a = 0; a < f->getUserAttributeCount(); ++a) printAttr(f->getUserAttributeByIndex(a));
    }
    if (TypeReflection* tr = m->getLayout()->findTypeByName("LitPass")) {
        printf("  struct LitPass: %u attrs\n", tr->getUserAttributeCount());
        for (unsigned a = 0; a < tr->getUserAttributeCount(); ++a) printAttr(tr->getUserAttributeByIndex(a));
    } else printf("  LitPass not found\n");
    // Field attribute via the linked program layout.
    IComponentType* parts[] = {m};
    Slang::ComPtr<IComponentType> comp; s->createCompositeComponentType(parts, 1, comp.writeRef(), diag.writeRef());
    Slang::ComPtr<IComponentType> linked; comp->link(linked.writeRef(), diag.writeRef());
    ProgramLayout* L = linked->getLayout();
    for (unsigned p = 0; p < L->getParameterCount(); ++p) {
        VariableLayoutReflection* v = L->getParameterByIndex(p);
        printf("  param %s kind=%d\n", v->getName(), (int)v->getTypeLayout()->getKind());
        TypeLayoutReflection* el = v->getTypeLayout()->getElementTypeLayout();
        if (!el) continue;
        for (unsigned fi = 0; fi < el->getFieldCount(); ++fi) {
            VariableReflection* fv = el->getFieldByIndex(fi)->getVariable();
            printf("    field %s offset=%zu attrs=%u\n", fv->getName(), el->getFieldByIndex(fi)->getOffset(), fv->getUserAttributeCount());
            for (unsigned a = 0; a < fv->getUserAttributeCount(); ++a) printAttr(fv->getUserAttributeByIndex(a));
        }
    }
    // Compile both entry points to SPIR-V to prove the attributes don't break codegen.
    for (int e = 0; e < m->getDefinedEntryPointCount(); ++e) {
        Slang::ComPtr<IEntryPoint> ep; m->getDefinedEntryPoint(e, ep.writeRef());
        IComponentType* c2[] = {m, ep};
        Slang::ComPtr<IComponentType> cc, ll; s->createCompositeComponentType(c2, 2, cc.writeRef(), nullptr);
        cc->link(ll.writeRef(), nullptr);
        Slang::ComPtr<IBlob> code; ll->getEntryPointCode(0, 0, code.writeRef(), diag.writeRef());
        printf("  spirv[%d] %zu bytes\n", e, code ? code->getBufferSize() : 0);
    }
}
