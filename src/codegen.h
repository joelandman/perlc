#pragma once
#include "ast.h"
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/DIBuilder.h>
#include <llvm/IR/DebugInfoMetadata.h>
#include <llvm/IR/MDBuilder.h>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/* A scope frame maps variable names → alloca (PerlValue*) */
using Scope = std::unordered_map<std::string, llvm::Value *>;

/* Forward declaration — ScopeGuard (below) references the full CodeGen type. */
class CodeGen;

/* RAII guard that pops the current Perl scope when the enclosing function
   exits — normally OR via exception unwinding. Without this, a C++ exception
   thrown mid-codegen (e.g. a parse/emit error inside a nested block) would
   unwind past the matching popScope(), leaking one scope frame. The *next*
   enclosing emitBlock/emitBlockLast would then popScope() the wrong (outer)
   frame, leaving the innermost frame dangling: its scope size never returned
   to the file-scope depth, so file-scope `my` scalars were misclassified and
   emitted to a local alloca instead of a package global (making them
   invisible to subs). Register enter() right after pushScope(); the destructor
   always pops exactly once. */
class ScopeGuard {
public:
    explicit ScopeGuard(CodeGen &cg) : cg_(cg) {}
    ~ScopeGuard();
    ScopeGuard(const ScopeGuard &) = delete;
    ScopeGuard &operator=(const ScopeGuard &) = delete;
private:
    CodeGen &cg_;
};

class CodeGen {
public:
    CodeGen(bool debug = false, int optLevel = 0);

    /* asDoLib: emit a `PerlValue *__perlc_do_run(PerlArray*, int)` entry
       point (for a `do FILE`-loadable shared library, D24) instead of a
       normal `main(int,char**)`. asEvalPad: same entry point, but bind
       free names from the eval pad (string `eval EXPR` via --eval-lib). */
    void compile(const Node &program, const std::string &moduleName,
                 bool asDoLib = false, bool asEvalPad = false);
    void setDataSection(std::string s) { dataSection_ = std::move(s); hasDataSection_ = true; }
    void setEnglishEnabled(bool v) { englishEnabled_ = v; }
    void setThreadsShared(bool v) { threadsShared_ = v; }
    void setGlobalWarnings(bool v) {   /* D299d: -w */
        defaultWarn_.uninit = defaultWarn_.numeric = defaultWarn_.misc = defaultWarn_.untie = v;
        defaultWarn_.substr = defaultWarn_.io = defaultWarn_.recursion = defaultWarn_.printf_ = v;
        defaultWarn_.void_ = defaultWarn_.redefine = v;
        warn_ = defaultWarn_;
    }
    void setAutodieEnabled(bool v) { autodieEnabled_ = v; }
    void setOpenStdUtf8(bool v) { openStdUtf8_ = v; }
    void setIncDirs(std::vector<std::string> dirs) { incDirs_ = std::move(dirs); }
    /* D300: (Pkg::name, Module::name) for every imported sub, registered
       at startup so can / \&{"Pkg::name"} / Pkg->name find it. */
    void setNativeDefined(std::set<std::string> s) { nativeDefined_ = std::move(s); }
    void setNativeTarget(std::map<std::string, std::string> m) { nativeTarget_ = std::move(m); }
    void setImportAliases(std::vector<std::pair<std::string,std::string>> a) {
        importAliases_ = std::move(a);
    }
    /* Modules inlined at compile time. Runtime require of one of these
       returns true without compiling the file again. */
    void setRequiredModules(std::vector<std::string> names) {
        requiredModules_ = std::move(names);
    }
    void writeIR(const std::string &path);
    void writeBC(const std::string &path);
    void dumpIR();



    void initializeDebugInfo(const std::string &sourceFile);
    llvm::DILocation *getDebugLoc(int line, llvm::DIScope *scope = nullptr);

    /* const accessor for the file's static D135 walkers (they take a
       const CodeGen&, which cannot touch private members directly).
       Reports whether Stage 37's whole-program call-site analysis proved
       'nm' to be an exact-i64 @_-parameter for the scan-root 'body'. */
    bool atArgIntProvableByBody(const Node *body, const std::string &nm) const;

    /* Stage 39 (E4): inline in-place float element store on row-typed PVs
       (promote + REF_ARRAY-of-float-boxes fast path; exact boxed fallback
       to perl_array_set_row). */
    void emitRowElemStoreFast(llvm::Value *rowPv, llvm::Value *idx, llvm::Value *f);

    /* Stage 40 (E6): known-arity @_ unpacks → per-sub i64-args variant
       (`<sub>_ai`), whose body binds each raw i64 param straight into the
       unboxed int alloca — no args array, no get_ref/to_int, no per-call
       arg box. Qualified at the Stage-37 lattice: every unpacked param
       provable, contiguous slots, all call sites exact-arity int-shaped,
       no prototype, no captures/ref-taking/dynamic dispatch (frames and
       the wantarray pair are kept — only the array+boxing machinery is
       skipped). */
    std::unordered_set<std::string> subAiNames_;        /* by subLLVMName */
    std::unordered_map<std::string, size_t> subAiArity_;/* by subLLVMName */
    std::unordered_map<const Node *, std::vector<std::string>> subAiParams_;
    bool argsIntEntry_ = false;                          /* emitting an _ai variant */
    std::vector<llvm::Value *> aiParams_;                /* the _ai i64 params */
    void emitSubAiVariant(const Node &n, const std::vector<std::string> &pnames);

    /* Stage 41 (flat-row kernel loop dual-emit, 2026-11-05): while emitting
       the FLAT variant of a qualified counted loop, the pair-read and
       element-store emitters short-circuit to direct indexed GEPs — no tag
       dispatch, no promote, no calls. Soundness: a per-iteration prelude
       AND-proves every row variable's tag is a packed pair row
       (PERL_FLAT_ARRAY with >= 2*bound elements, or PERL_CPLX_ROW — Stage
       42 — with >= bound pairs), the PV is not thread-shared, and (WAR
       versioning for the vectorizer) every (writer, other) pair of packed
       data pointers is distinct — reader/reader sharing is exempt (loads
       never conflict; the mbs shapes alias the c rows with the z rows).
       The general variant (the ordinary machinery, verbatim) covers all
       other runtime shapes. Disable with PERLC_OPT_DISABLE=st41. */
    bool flatKernelMode_ = false;   /* rows are proven packed pair rows + in-range */
    bool fkKernelVec_ = false;      /* Stage 42: the FLAT variant's loop carries the enable-only vec hint */
    bool refKernelMode_ = false;    /* rows are proven REF_ARRAY + in-range (boxes) */
    bool fkEmitting_ = false;       /* inside tryEmitFlatKernelFor's own re-emissions */
    bool fkOuterEmitting_ = false;  /* Stage 45 outerpar: outer loop's own structure is being emitted (bypass cert) */
    bool fkNoParDispatch_ = false;  /* Stage 45 outerpar: nested inner kernels run their seq flat body, never their pool dispatch */
    std::unordered_set<std::string> knownFlatRows_;
    std::unordered_set<std::string> knownRefRows_;
    /* Inlined (compile-time) user-sub body being emitted (tryEmitInline):
       maps an inlined sub's param name -> how many nested inlined bodies
       currently open declare that (same) name. Reads of such a name are
       forced onto the boxed path (never the i64/float fast path, which
       resolves via intScopes_/floatScopes_ and would leak to an outer
       scope's same-named var, e.g. process's $v when inlined
       doubler/halver both declare `my ($v)`). The depth (not a plain set)
       is required so a deeper inlined body sharing a param name with a
       shallower one does not erase the shallower one's shadow on exit. */
    std::unordered_map<std::string, int> inlinedParams_;
    /* Scope-depth floor for the current inlined body's OWN intScopes_/
       floatScopes_ entries. Params are bound into the scope pushed by
       tryEmitInline at index >= this floor; a fast-path (int/float) read of
       an inlined param that resolves BELOW the floor is reading an ENCLOSING
       scope's same-named var (a leak) and must be blocked. 0 = no inlined
       body active. See the inlinedParamDepth_ shadowing fix. */
    int inlinedOuterDepth_ = 0;
    /* Stage 42: per-row certified packed-buffer pointer inside the FLAT
       variant (select(tag==FLAT, pv.pval, pv.pval->data)) — consumed by the
       pair-read/store emitters so they index raw doubles for FLAT and CPLX
       rows alike. Filled at the fk.pre branch; cleared with the other
       per-variant IR caches. */
    std::unordered_map<std::string, llvm::Value *> fkKernelData_;
    bool tryEmitFlatKernelFor(const Node &n);
    bool tryEmitFkIfConvert(const Node &n);  /* FK uniform-branch if-conversion (LV lever) */
    llvm::Value *tryFkRowElemStore(const Node &n, bool needValue); /* certified FK row store (LV lever) */
    llvm::GlobalVariable *fkVoidSentinel_ = nullptr; /* non-null discard PV for void FK stores */
    bool fkParBodyPurity(const Node &s,   /* Stage 45 autopar: parallel-eligibility certification */
                         const std::unordered_set<std::string> &rowSet,
                         const std::string &idxBare,
                         std::unordered_set<std::string> &locals);
    llvm::Function *emitFkParWorker(const Node &n,
                                    const std::vector<std::string> &rowNames,
                                    const std::string &idxBare);

     /* Stage 45 outerpar: certify a counted loop whose body is a single
        inner counted FK loop + per-outer row binds; parallelise the OUTER
        loop and run the inner kernel inline inside each worker. */
     bool tryEmitFlatKernelOuterFor(const Node &n);
     /* Stage 45 outerpar: emit one outer-counted-loop body -- row binds
        normally, the single inner counted loop flat/autopar-off. */
     void emitBatchedBody(const Node &body);
      /* Stage 45 outerpar: the pool worker for a certified outer loop --
        loops the outer index over [lo,hi) and emitsBatchedBody per step,
        registering each captured outer container by name. */
      llvm::Function *emitFkParWorkerOuter(const Node &n,
                                           const std::vector<std::string> &containerNames);
      /* Stage 45 outerpar: emit a certified outer counted loop over [lo,hi)
        (seq path [0,bound); pool worker [chunk) with lo,hi) -- index as
        unboxed i64, body runs emitBatchedBody (inner kernel flat). */
      void emitFkBatchedOuter(const Node &n, const std::string &idxBare,
                              llvm::Value *lo, llvm::Value *hi,
                              llvm::BasicBlock *exitAfter);

    /* Stage 46 (mappar): auto-parallel map/grep/foreach-@arr, integer-range
       foreach with disjoint $a[$i] stores, list-yielding map concat, and
       per-chunk die slots. Knob PERLC_OPT_DISABLE=mappar (also off with
       autopar). */
    bool mapParBodyPurity(const Node &s, const std::string &aliasBare,
                          std::unordered_set<std::string> &locals,
                          bool rangeElem = false,
                          std::vector<std::string> *rangeArrays = nullptr,
                          bool *hadRangeStore = nullptr,
                          const std::string *iterArrayName = nullptr,
                          std::vector<std::string> *appendDests = nullptr,
                          std::vector<std::string> *reduceVars = nullptr);
    /* Closed sort comparator: reads of $a/$b, captures, and body-`my`;
       no outer writes, calls, I/O, regex, or die. Knob sortpar. */
    bool sortCmpIsPure(const Node &s);
    bool mapParScalarYield(const Node &n) const;
    bool mapParListYield(const Node &n) const;
    void emitParDiePrologue(llvm::Value *dieSlot, llvm::Value *iSlot);
    void emitParDieEpilogue();
    bool mapParHasLexical(const std::string &bare) const;
    std::vector<std::string> mapParOuterCapNames(const Node &body,
                                                 const std::string &aliasBare);
    llvm::Value *mapParLoadOuterCap(const std::string &bare);
    void mapParBindOuterCaps(llvm::Value *ctxArg, int baseOff,
                             const std::vector<std::string> &names);
    llvm::Function *emitMapGrepParWorker(const Node &n, bool isMap,
                                         const std::string &aliasBare,
                                         bool concat,
                                         const std::vector<std::string> &outerCaps);
    void emitMapGrepParIter(const Node &n, bool isMap, bool concat,
                            llvm::Value *elem, llvm::Value *udAlloca,
                            llvm::Value *outOrMask, llvm::Value *i);
    void emitMapGrepParDispatch(const Node &n, bool isMap, bool concat,
                                llvm::Value *inputArr, llvm::Value *resultArr,
                                llvm::Value *len);
    llvm::Function *emitForeachParWorker(const Node &n,
                                         const std::string &aliasBare,
                                         const std::string &appendDest,
                                         const std::string &reduceName,
                                         const std::vector<std::string> &outerCaps);
    bool tryEmitForeachArrPar(const Node &n, llvm::Value *tmpArr,
                              bool ownsTmpArr, bool ncTmp,
                              llvm::Value *ownedForeach,
                              llvm::BasicBlock *exit,
                              llvm::BasicBlock *bodyBB,
                              llvm::BasicBlock *stepBB);
    llvm::Function *emitForeachRangeParWorker(const Node &n,
                                              const std::string &idxBare,
                                              const std::vector<std::string> &arrNames,
                                              const std::string &appendDest,
                                              const std::string &reduceName,
                                              const std::vector<std::string> &outerCaps);
    bool tryEmitForeachRangePar(const Node &n, const std::string &idxBare,
                                llvm::Value *lo, llvm::Value *hi,
                                llvm::Function *fn, llvm::BasicBlock *exit,
                                llvm::BasicBlock *bodyBB,
                                llvm::BasicBlock *stepBB);
    /* Boxed closed C-style for (my $i = LO; $i < HI; $i++) with disjoint
       $a[$i] stores / append / i64 reduce. Same worker as range foreach.
       Knob mappar (also off with autopar). */
    bool tryEmitCForRangePar(const Node &n, llvm::Function *fn,
                             llvm::BasicBlock *exit, llvm::BasicBlock *bodyBB,
                             llvm::BasicBlock *stepBB);
     llvm::Value *scalarVarRawPv(const std::string &rawNm); /* scopes_ load, no D105 promote */
    void emitFlatPairLoad(llvm::Value *dataPtr, llvm::Value *idx, llvm::Value *&re, llvm::Value *&im);
    void emitRefPairLoad(llvm::Value *rowPv, llvm::Value *idx, llvm::Value *&re, llvm::Value *&im);

    /* Stage 42 (packflat): at a sub's `return \@r;` site — when a codegen
       scan proves @r is sub-local with no alias escapes outside return
       positions (no other \refs, no element refs, no local(), no nested
       subs referencing it) — pack the boxed interleaved numeric row into a
       refcounted PERL_CPLX_ROW (perl_pack_flat_row) before the value is
       handed out. Observed as a REF-like aliasable value (clone shares the
       packed buffer); the boxed array keeps today's lifetimes. On refusal
       (NULL from runtime, e.g. odd length / non-numeric element) the plain
       REF_ARRAY hand-out stays — byte-identical to today. Gate:
       PERLC_OPT_DISABLE=packflat. */
    void tryPackFlatReturnHook(const Node &ret, llvm::Value *&v);

    /* Inline the D105 promote's no-op fast path at read time (Stage 38).
       perl_promote_ref_array as a call cost ~15% of regex-heavy and was on
       every hot-loop var/element read (nb: the whole loop ran 24x slower
       than with this inline). Inlined it's two tag compares + a branch;
       the promote call sits behind it only for genuinely-FLAT/FLOAT_PAIR
       values. Same semantics as the call. */
    void emitPromoteInline(llvm::Value *pv);

private:
    /* ctx_ is heap-allocated so it can be released to ThreadSafeModule
       while all ctx_ references in this class remain valid. */
    std::unique_ptr<llvm::LLVMContext> ctx_owned_;
    llvm::LLVMContext                 &ctx_;       /* = *ctx_owned_ */
    std::unique_ptr<llvm::Module>      mod_;
    llvm::IRBuilder<>                  builder_;

    bool                           debug_ = false;
    int                            optLevel_ = 0;

    /* Step 3/4: systematic opt stage control for diagnosis + re-architecture.
       Disable via PERLC_OPT_DISABLE="flatdouble,allflat,stage31,stage23,..."
       Only Stage 23 (allflat) and Stage 31 (flatdouble) have active gated code.
       Stage 32/33 names are accepted by the gate (for compatibility) but have no bodies.
       Non-gated foundational passes (FLAT_ARRAY 22, DerefAV, FLOAT_PAIR, F64 fastpath,
       sub inlining, TBAA) remain always-on. */
    std::unordered_set<std::string> disabledStages_;
    std::unique_ptr<llvm::DIBuilder> dib_;
    llvm::DICompileUnit           *cu_ = nullptr;
    llvm::DIFile                  *file_ = nullptr;
    llvm::DISubprogram            *currentSP_ = nullptr;

    /* runtime type: opaque pointer (PerlValue*) */
    llvm::PointerType *perlPtrTy_;
    llvm::PointerType *arrayPtrTy_;

    /* TBAA access tags — attached to inline GEP+load/store so LLVM can prove
       PerlValue tag/fval stores don't alias PerlArray.elems loads */
    llvm::MDNode *tbaaAvElemsTag_ = nullptr;  /* PerlArray.elems  (ptr  @ offset 0) */
    llvm::MDNode *tbaaPvTagTag_   = nullptr;  /* PerlValue.tag    (i32  @ offset 0) */
    llvm::MDNode *tbaaPvFvalTag_  = nullptr;  /* PerlValue.fval   (f64  @ offset 8) */
    llvm::MDNode *tbaaAvElemTag_      = nullptr;  /* PerlValue* element of elems[] array */
    llvm::MDNode *tbaaFlatDoubleTag_  = nullptr;  /* double element of flat double[] array */
    void setTBAA(llvm::Value *v, llvm::MDNode *tag);

    /* scope stack */
    std::vector<Scope>             scopes_;
    /* array variable scope */
    std::vector<std::unordered_map<std::string, llvm::Value *>> arrayScopes_;
    /* hash variable scope */
    std::vector<std::unordered_map<std::string, llvm::Value *>> hashScopes_;
    /* stable PerlValue* for each my-variable, freed on scope exit */
    std::vector<std::vector<llvm::Value *>> pvScopes_;
    /* unboxed numeric variables: name → double alloca */
    std::vector<std::unordered_map<std::string, llvm::Value *>> floatScopes_;
    /* unboxed integer variables: name → i64 alloca */
    std::vector<std::unordered_map<std::string, llvm::Value *>> intScopes_;
    /* cached PerlArray* for @_ array-ref args: name → ptr alloca (PerlArray*) */
    std::vector<std::unordered_map<std::string, llvm::Value *>> derefAVScopes_;
    /* per-loop row cache: "outerVar\x01indexVar" → ptr alloca (inner PerlArray*) */
    std::vector<std::unordered_map<std::string, llvm::Value *>> rowAVScopes_;
    /* per-loop flat row cache: "outerVar\x01indexVar" → ptr alloca (double*, null if not flat) */
    std::vector<std::unordered_map<std::string, llvm::Value *>> flatRowScopes_;
    /* Stage 35: unboxed (re,im) for a local assigned from $row->[$i] */
    struct CplxPairSlots { llvm::Value *re; llvm::Value *im; };
    std::vector<std::unordered_map<std::string, CplxPairSlots>> pairScopes_;
    /* Stage 23: per-outer-loop allflat pre-check: outerVar → i1 alloca (1 if all rows flat) */
    std::unordered_map<std::string, llvm::Value *> avAllflatSlots_;
    /* Stage 30: for float vars assigned via sqrt(x), track x so that
       v*v can be replaced by x and v*v*v can be replaced by x*v (1 fewer fmul on critical path) */
    llvm::Value *lastSqrtInput_ = nullptr;
    std::unordered_map<std::string, llvm::Value *> floatSqrtOf_;
    /* Perf item 2: per-call-site memo slot for constant regex literals
       (allocated as file-static globals; the runtime pins the compiled
       pattern — never LRU-evicted, freed by perl_cleanup). */
    int regexMemoSeq_ = 0;
    /* Match-subject reads stringify in place and do not create a second
       array-ref alias, so D105 promote (FLAT/FLOAT_PAIR → REF_ARRAY) is
       a no-op for the match and only adds a CFG diamond per element. */
    bool skipPromoteOnRead_ = false;
    /* scanMatchGlobalUse: this unit reads $&/`/' (amp) or $1/%+ (caps).
       Forces capture install and refuses regex in mappar. */
    bool matchAmpNeeded_ = false;
    bool matchCapsNeeded_ = false;
    /* D10: per-compilation counters (reset in compile()) */
    int sortCmpCounter_ = 0;
    int substEvalCounter_ = 0; /* D38c: unique names for s///e eval fns */
    int stateSeq_ = 0;
    int endSeq_ = 0;
    int globIterSeq_ = 0; /* D164: per-callsite scalar-context glob() iterator state */
    /* Stage 31: flat-double read cache: (outerNm\x01idxNm\x01elemIdx) → f64 Value*.
       Eliminates redundant loads like body[j][6] appearing 3× in the velocity-update
       block; invalidated only when the exact (outerNm, idxNm, elemIdx) is written. */
    std::unordered_map<std::string, llvm::Value *> flatDoubleCache_;

    /* Helper for Step 3 diagnosis: returns false if the named stage
        (e.g. "flatdouble", "allflat", "stage31", "stage32", "stage33")
        has been disabled via PERLC_OPT_DISABLE or setDisabledStages. */
    bool isOptStageEnabled(const std::string& raw) const {
        std::string name = raw;
        for (auto &c : name) c = (char)tolower(c);
        if (disabledStages_.count(name)) return false;
        if (name == "stage31" || name == "flatdouble" || name == "flat_double") {
            if (disabledStages_.count("stage31") || disabledStages_.count("flatdouble") || disabledStages_.count("flat_double")) return false;
        }
        if (name == "stage23" || name == "allflat") {
            if (disabledStages_.count("stage23") || disabledStages_.count("allflat")) return false;
        }
        if (name == "stage32" || name == "loopderef" || name == "derefhoist") {
            if (disabledStages_.count("stage32") || disabledStages_.count("loopderef") || disabledStages_.count("derefhoist")) return false;
        }
        if (name == "stage33" || name == "knowntag") {
            if (disabledStages_.count("stage33") || disabledStages_.count("knowntag")) return false;
        }
        if (name == "stage34" || name == "loopvec") {
            if (disabledStages_.count("stage34") || disabledStages_.count("loopvec")) return false;
        }
        if (name == "stage35" || name == "cplxrow") {
            if (disabledStages_.count("stage35") || disabledStages_.count("cplxrow")) return false;
        }
        return true;
    }

    /* Phase 3: names of shared scalars (declared with `: shared`).  Used
       to route reads/writes through the atomic primitive helpers so the
       codegen for `$x`, `$x = v`, `$x++`, `$x += N` (on a shared scalar)
       calls perl_atomic_load / perl_atomic_store / perl_atomic_inc /
       perl_atomic_dec / perl_atomic_add instead of plain loads and the
       non-atomic perl_assign.  The set is populated in `case NK::My`
       (shared branch) and is read in `case NK::ScalarVar` (rval),
       `case NK::Assign` (ScalarVar LHS), `case NK::UnaryOp` (++/-- on
       shared ScalarVar), and `case NK::CompoundAssign` (numeric op on
       shared ScalarVar). */
    std::unordered_set<std::string> sharedScalarNames_;

    /* file-scope (top-level my) globals — accessible from subroutines.
       The map holds the pointer slot. In a normal compile that slot is a
       module-level GlobalVariable. In a --do-lib compile (D58) the
       PerlValue still comes from the process-wide registry
       (perl_get_or_create_global_scalar) so repeated `do` shares one
       cell; D216 keeps the slot itself a GlobalVariable too. An alloca
       in __perlc_do_run cannot be loaded from a named sub, which is a
       separate LLVM function ("Referring to an instruction in another
       function!"). Value* rather than GlobalVariable* so every consumer
       just loads through the pointer. */
     std::unordered_map<std::string, llvm::Value *> fileScalarGlobals_;
     /* D78: file-scope variables initialized with integer literals > 2^53.
        These cannot safely use the F64 fast path because converting to double
        would lose precision. Excluded from canEmitF64 for ScalarVar. */
     std::unordered_set<std::string> fileScalarLargeInt_;
     /* D97: file-scope variables that may hold blessed objects (assigned from
        MethodCall or BlessFunc). These cannot use the F64 fast path because
        arithmetic on blessed objects must go through the overload dispatch
        in perl_add/perl_mul/etc.  Excluded from canEmitF64 for ScalarVar. */
     std::unordered_set<std::string> fileScalarBlessed_;
     /* D203 (2026-11-07): file-scope variables that may hold NON-NUMERIC PVs
        (rows/refs) — assigned from a sub call or a ref/deref shape. The
        file-scope F64 fallback perl_to_float(reads an fval field of a row PV)
        coerces whatever's there (garbage zero) — e.g. `$arr->[1] = $a` with
        $a = mk() boxed a float instead of the row. Excluded from canEmitF64
        and emitExprF64 exactly like fileScalarBlessed_. */
     std::unordered_set<std::string> fileScalarRowish_;
    std::unordered_map<std::string, llvm::GlobalVariable *> fileArrayGlobals_;
    std::unordered_map<std::string, llvm::GlobalVariable *> fileHashGlobals_;
    int fileScopeDepth_ = -1;   /* scopes_.size() that corresponds to file scope */
    bool inMainBody_ = false;   /* true only while emitting the top-level program body */
    bool asDoLib_ = false;      /* D24/D58: compiling in --do-lib mode (see compile()) */
    bool englishEnabled_ = false;
    bool threadsShared_ = false;   /* D299 */
    bool autodieEnabled_ = false;
    bool openStdUtf8_ = false;
    std::vector<std::string> incDirs_;
    std::vector<std::pair<std::string,std::string>> importAliases_;
    std::set<std::string> nativeDefined_;
    std::map<std::string, std::string> nativeTarget_;   /* D301: see main.cpp g_nativeTarget */
    llvm::Function *nativeWrapperFn(const std::string &name);
    std::string callSubName(const std::string &name);   /* #11 */
    bool isNativeCall(const Node &n);
    llvm::Value *emitNativeReturn(const Node &call);
    void pushSuffixArgs(llvm::Value *av, const Node &n);
    std::vector<std::string> requiredModules_;
    bool asEvalPad_ = false;    /* --eval-lib: bind outer `my` cells from the eval pad */
    bool hasDataSection_ = false;
    std::string dataSection_;   /* text after __DATA__/__END__ */
    bool allNamesCaptured_ = false; /* function contains eval EXPR: skip int/float unbox */
    std::vector<std::string> evalPadScalars_;
    std::vector<std::string> evalPadArrays_;
    std::vector<std::string> evalPadHashes_;
    /* Stage 23: when true, all 2D-array rows are known FLAT_ARRAY — skip flat/norm condBrs */
    bool inFlatOnly_ = false;

    /* current function */
    llvm::Function                *currentFn_ = nullptr;
    /* Stage 24a: true when current sub emitted perl_push_wantarray at entry */
    bool                           currentSubNeedsWantarray_ = true;
    /* D64: scalar names captured by some closure (AnonSub, or sort{}'s
       custom comparator) anywhere within the function currently being
       compiled — computed once per function entry (emitSub/AnonSub/the
       top-level program body) via collectClosureCapturedNames(). A `my
       $var = <literal>` declaration whose name is in this set must not
       use the unboxed int/float fast path (intScopes_/floatScopes_,
       which has no real PerlValue* for a closure to later share) even
       though the fast path would otherwise apply — see D64 in TESTS.md. */
     std::unordered_set<std::string> capturedNamesInCurrentFn_;
     /* D196: names of `my` decls whose backing placeholder was hoisted into a
        short-circuit preheader (see hoistMyDeclsInRhs); the RHS's own my-decl
        emission reuses those placeholders instead of minting a branch-local
        one its scope-cleanup free would then fail to dominate. */
     std::unordered_set<std::string> myHoisitNames_;
     /* Names of `my` decls hoisted by an if/elsif condition's pre-if hoist
        (case NK::If), including those nested inside a short-circuit BinOp
        condition (e.g. `elsif ($c && (my $p = ...))`). Preserved across
        hoistMyDeclsInRhs's per-short-circuit myHoisitNames_ clear so the
        branch's own my-decl emission reuses the pre-if placeholder (whose
        scope-exit free then dominates the if.end merge). */
     std::unordered_set<std::string> ifCondHoistNames_;
     /* Names (bare, no '@') of array `my` decls inside a short-circuit
        (&&/||//) RHS that hoistMyDeclsInRhs marked. The NK::My array case
        backs them with an entry-block PerlArray* slot (which dominates uses
        outside the RHS block) instead of a bare SSA value, and lookupArray
        loads through it. Erased when the decl is emitted. */
     std::unordered_set<std::string> arrayHoisitNames_;
     /* D223: scalar `my` placeholders hoisted to the enclosing block's
        entry so a `goto` that jumps past the declaration still dominates
        the scope-exit perl_free. Parallel to myHoisitNames_, but not
        cleared by short-circuit hoisting. blockEntryMyOrder_ is the
        nested-block rewind stack (inner names above the mark). */
     std::unordered_set<std::string> blockEntryMy_;
     std::vector<std::string> blockEntryMyOrder_;
     /* D56: warnings pragma state (set from parser at compile() entry) */
     bool warningsEnabled_     = false;
     bool warningsUninitialized_ = false;
     /* D87: -1=inherit caller (last-expr only), 0=scalar (default), 1=list, 2=void */
     int                            callCtx_ = 0;
     /* body of the currently-emitting named sub (for @_ arg promotion analysis) */
    const Node                    *currentSubBody_ = nullptr;
    const Node                    *mainBody_ = nullptr;       /* D135: program root for bare-block-at-file-scope promotion scans */
    /* D124: state for __SUB__ resolution — name of the currently-emitting
       named sub ("" outside named subs) and whether the currently-emitting
       body is an anonymous closure (AnonSub / sort comparator). */
    std::string                    currentSubName_;
    bool                           inAnonSubEmit_ = false;
    /* Stage 25: promotion kind for @_ args identified before sub body emission */
    enum class PPKind { Int, Float, DerefAV };
    std::unordered_map<std::string, PPKind> prePromotedArgs_;

    /* Stage 37: for each SubDef node, the @_-unpacked scalar param names
       whose runtime value EVERY whole-program direct call site provably
       passes as an exact i64 (all sites positionally supply the argument and
       its expression is int-shaped under the callee's own assumed-int params
       plus the enclosing body's D135 int set — self-recursion resolves
       against the callee's own assumed params). The unpack then takes the
       unboxed-i64 fast path: `perl_to_int` on an INT PV is the identity, so
       any subsequent use — including string contexts and returns (boxing on
       demand reproduces the identical INT PV) — is observably exact.
       Poisoned to empty whenever dynamic dispatch shapes exist (string eval,
       do FILE, runtime require, dynamic typeglob assignment). Params that
       are reference-taken, symbolically deref'd, local()'d targets, state()
       targets, or closure-captured are excluded individually. */
    std::unordered_map<const Node *, std::unordered_set<std::string>>
        atArgIntProvable_;
    /* The same proven params, keyed by the ROOT SCAN BODY — d135's write-
       walk consults this (a body's own unpack writes keep their int shape
       exactly for proven members; unknown-origin unpacks refuse it). */
    std::unordered_map<const Node *, std::unordered_set<std::string>>
        atArgIntProvableByBody_;
    void analyzeAtArgIntUnboxing(const Node &program);
    /* loop control blocks */
    struct LoopLabel { std::string name; llvm::BasicBlock *exit; llvm::BasicBlock *cont; llvm::BasicBlock *redo; };
    std::vector<llvm::BasicBlock *> loopExits_;
    std::vector<llvm::BasicBlock *> loopContinues_;
    std::vector<llvm::BasicBlock *> loopRedos_;  /* redo target = body start */
    std::vector<LoopLabel>          loopLabels_; /* labeled loop support */
    std::unordered_map<std::string, llvm::BasicBlock *> stmtLabels_; /* goto LABEL */
    /* `return` inside eval{} targets the nearest enclosing eval block (its
       value becomes the eval's result; execution resumes after the eval,
       NOT the enclosing sub) — real Perl semantics, distinct from die.
       Stack (not a single Value) to support nested eval{}; NK::AnonSub
       saves/clears/restores this the same way it does scopes_ etc., since
       an anon sub's own `return` must NOT be captured by an enclosing
       eval — it targets the anon sub itself. Named subs don't need the
       same save/restore: they're compiled as an entirely separate pass,
       never nested inside this stack's push/pop in the same call frame. */
    struct EvalReturnTarget { llvm::Value *resultAlloca; llvm::BasicBlock *endBB; };
    std::vector<EvalReturnTarget>   evalReturnTargets_;
    /* local() save depth at function entry (alloca holding i32) */
    llvm::Value *localDepthAlloca_ = nullptr;
    /* eval { BLOCK }: depth + slots so `return` inside eval stores the value
       and branches to the eval's endBB (Perl semantics) instead of die/ret. */
    int inEval_ = 0;
    llvm::Value *evalBodyRes_ = nullptr;       /* alloca PerlValue* */
    llvm::BasicBlock *evalEndBB_ = nullptr;
    /* caller() support: current package name and source file */
    std::string currentPackage_ = "main";
    llvm::Value *readlineFhArg(const Node &n);
    bool anonRtChecked_ = false;   /* #11: AnonArray scalar elements checked numeric */
    bool anonForceBoxed_ = false;  /* #11: AnonArray built boxed (a non-number element) */
    std::string sourceFile_;
    /* #11: the file a die/warn/caller location names — an inlined
       module's own path (warnFile_, set per file marker and per sub), else
       the main script */
    const std::string &curFile() const { return warnFile_.empty() ? sourceFile_ : warnFile_; }

    /* Sub-task 2 (named-sub closure capture): the AST nodes of every
       top-level named sub.  Populated in `compile()` (and the
       eval-string JIT), consumed by `case NK::RefSub` when emitting
       `\&subname` so it can build a closure that captures the
       enclosing scope's shared scalars.  The matching sub body
       emission in `emitSub()` reads `subCaptures_[name]` to know
       which captures to load with `perl_get_capture(i)`. */
    std::vector<const Node *> subs_;
    /* MVP #1 (do-eval-options (a)): parsed bodies of constant-string evals
    whose subs we reclaim at compile time (see the eval handler). Stored
    here so their AST nodes stay alive — collectSubDefs pushes raw
    &node pointers into subs_, and those must outlive the emitSub loop
    at compile() end. Cleared at the top of compile(). */
    std::vector<NodePtr> pendingEvalBodies_;
    std::unordered_map<std::string, std::vector<std::string>> subCaptures_;
    /* names that appear as *NAME = ... in this compilation — package
       $NAME/@NAME/%NAME (when not a lexical) route through the glob table */
    std::unordered_set<std::string> globNames_;
    /* D192: the program assigns to a computed typeglob (*$name / *{EXPR}).
       Call sites then skip AST inlining and consult the dynamic sub table
       before the direct LLVM call. Programs without that assignment keep
       today's direct calls. */
    bool dynamicGlobAssign_ = false;
    /* D192: \&{EXPR} appears, so compile-time subs must be findable by
       bare name in the method table (normally only :: names are registered). */
    bool dynamicCodeRef_ = false;

    /* AST-level inline subs: subs with (my (@params)=@_; return expr) body.
       At call sites these are expanded directly, bypassing @_ construction. */
    struct InlineSub {
        std::vector<std::string> params;  /* param names without $ */
        const Node *bodyExpr;            /* the single return expression */
        const Node *def = nullptr;       /* D299d: its SubDef (warnings state) */
    };
    std::unordered_map<std::string, InlineSub> inlineSubs_;
    llvm::Value *tryEmitInline(const Node &callNode);  /* returns nullptr if not inlineable */

    /* Format/write support: registry of format declarations keyed by name.
       Each entry maps format_name → list of field nodes (each: sval=picture,
       args=variable exprs). Populated during FormatDecl emission, consumed
       by WriteStmt to look up variable expressions. */
    struct FormatField {
        std::string pictureText;
        NodeList varExprs;
    };
    std::unordered_map<std::string, std::vector<FormatField>> formatRegistry_;

    /* runtime function declarations */
    std::unordered_map<std::string, llvm::Function *> rtFuncs_;

    void declareRuntime();
    void runOptimization();
    llvm::Function *getRTFunc(const std::string &name);

    void pushScope();
    void popScope();
    /* ScopeGuard (a scoped RAII helper) needs to call popScope() on unwind;
       grant it access here. */
    friend class ScopeGuard;
    llvm::Value *lookupVar(const std::string &name);
    bool isGlobName(const std::string &name) const;
    int inlinedParamDepth_(const std::string &name) const;
    bool inlinedParamOwnSlot_(const std::string &nm) const;
    void declareVar(const std::string &name, llvm::Value *alloca);
    llvm::Value *lookupArray(const std::string &name);
    void declareArray(const std::string &name, llvm::Value *ptr);
    llvm::Value *lookupHash(const std::string &name);
    void declareHash(const std::string &name, llvm::Value *ptr);
    /* Undeclared bare @name / %name: the package global, via the runtime
       glob registry with a per-module cached pointer. */
    llvm::Value *undeclaredPackageContainer(const std::string &name, bool isHash);
    llvm::Value *undeclaredPackageSlot(const std::string &name, bool isHash);
    llvm::Value *undeclaredPackageScalarSlot(const std::string &nm);   /* D299c */
    /* true when a `my`/`our`/file-scope/glob declaration already owns the name */
    bool lookupArrayScoped(const std::string &name) const;
    bool lookupHashScoped(const std::string &name) const;
    std::unordered_map<std::string, llvm::GlobalVariable *> undeclArrayCache_;
    std::unordered_map<std::string, llvm::GlobalVariable *> undeclScalarCache_;   /* D299c */
    std::unordered_map<std::string, llvm::GlobalVariable *> undeclHashCache_;
     void trackPv(llvm::Value *pv);
     void emitScopeCleanup();  /* free all tracked pvs in all active scopes */
     /* D196: allocate the backing PerlValue* for every fresh `my` decl found
        in a short-circuit RHS (&& / || / //) in the current (preheader)
        block, so its scope-cleanup free isn't left dangling in a block the
        placeholder isn't dominated from. Returns the placeholder for the
        first hoisted decl (or nullptr if none), which the RHS's own my-decl
        emission then reuses instead of minting a fresh, branch-local one. */
     llvm::Value *hoistMyDeclsInRhs(const Node &rhsNode);
     /* D223: hoist scalar `my` that a goto earlier in this block can skip
        on the way to a later label. Returns nothing; records names in
        blockEntryMy_ / blockEntryMyOrder_. */
     void hoistMysSkippedByGoto(const Node &block);
     void rewindBlockEntryMy(size_t mark);
    void emitEvalPadFill();   /* dump in-scope my cells into the eval pad */
    void emitEvalPadBind();   /* --eval-lib: load pad cells into file-scope GVs */
    /* returns a PerlArray* Value for things that produce arrays */
    llvm::Value *emitArrayPtr(const Node &n);
    /* Store with the source location so a still-negative index dies as
       "Modification of non-creatable array value attempted". */
    void emitArrayCheckStore(llvm::Value *av, llvm::Value *idx, int line);
    void emitArraySet(llvm::Value *av, llvm::Value *idx, llvm::Value *val, int line);

    void   emitStmt(const Node &n);
    void   emitStmtInner(const Node &n);
    /* Statement-end temporaries: a call whose argument is a call result
       defers its argument array (perl_mortal_defer_args) and bumps
       mortalDefers_; emitStmt then frees back to its start mark. */
    int    mortalDefers_ = 0;
    void   freeDerefSource(llvm::Value *ref);   /* D299 */
    bool   callArgsHaveTemps(const Node &call) const;
    /* Release a call's argument array: defer it to statement end when an
       argument is a call result, else free it now. freeExcept selects
       perl_array_free_except (method/code-ref) over perl_array_free. */
    /* Returns the result to use: an aliasing call (D292) un-borrows it. */
    llvm::Value *releaseCallArgs(llvm::Value *argsArr, llvm::Value *result,
                                 const Node &call, bool freeExcept, bool alias = false);
    /* D225: printf's character count (an owned int PV). */
    llvm::Value *emitPrintf(const Node &n);
    llvm::Value *emitExpr(const Node &n);
    /* W22: symbolic-ref half of ${ EXPR } (shared by read + lvalue paths) */
    llvm::Value *emitSymbolicDeref(const Node &n);
    llvm::Value *emitBlock(const Node &n);
    llvm::Value *emitBlockLast(const Node &n); /* emits block, returns last expr value */
    /* D215: value of a trailing if/unless. The slot is an entry alloca of
       PerlValue*; non-null means the If emitter must store the taken arm
       (or the last false condition) there. realReturnInBlockValue_ makes a
       trailing `return` inside that value a real return — a do-block or
       grep body is not the sub's own return slot. swallowBlockReturn_ is
       the sort-comparator exception: its LLVM function returns i64, so a
       `return` there is the comparison result, not a PerlValue ret. */
    void emitIfAsValue(const Node &n);
    llvm::Value *emitIfArmValue(const Node &body);
    llvm::Value *captureTrailingIf(const Node &n);
    void storeOwnedBlockValue(llvm::Value *slot, llvm::Value *v);
    llvm::Value *ifValueSlot_ = nullptr;
    bool realReturnInBlockValue_ = false;
    bool swallowBlockReturn_ = false;
    /* Sort comparator (i64-returning LLVM function): a `return` in a
        non-trailing if-arm goes through emitStmt's real-return path, which
        otherwise emits `ret ptr` (a boxed PerlValue) — wrong for an i64
        return type (LLVM verify error). While this is set, the real-return
        path wraps the value in perl_to_int() so it emits ret i64, matching
        the trailing-return path. Tests: d215_sortcmp_nonlast_return. */
    bool comparatorI64Return_ = false;
    /* Scalar tie: the program contains `tie $scalar, ...`. Only then do
       boxed scalar reads call perl_tied_fetch and ++/--/op= on a scalar
       get bracketed by perl_tied_rmw_begin/end. Programs without a scalar
       tie emit the same IR as before. noTieFetch_ suppresses the read hook
       while emitting a tie/untie/tied operand (those need the raw cell). */
    bool hasScalarTie_ = false;
    bool hasContainerTie_ = false; /* program ties an array or hash */
    bool rmwTarget_ = false;       /* D299: emitLValue for ++/--/||= (perl_*_rmw) */
    /* D299: wantarray frames pushed by `do { }` blocks in the current sub or
       eval body; a `return` inside them pops these first so it reads (and
       leaves) the sub's own context. fnNeedsWantarray_: the sub's flag. */
    int  doFrameDepth_ = 0;
    bool fnNeedsWantarray_ = false;
    bool doBlockValue_ = false;     /* the next emitBlockLast is a do-block */
    /* D299d: lexical `use warnings` state (categories perlc emits) */
    struct WarnState { bool uninit = false, numeric = false, misc = false, untie = false,
                       substr = false, io = false, recursion = false, printf_ = false,
                       void_ = false, redefine = false, exec_ = false;
                       /* FATAL => ... (bit per category, same order) */
                       bool fUninit = false, fNumeric = false, fMisc = false, fUntie = false,
                            fSubstr = false, fIo = false, fRecursion = false, fPrintf = false,
                            fVoid = false, fRedefine = false, fExec = false; };
    /* D299f: compile-time warnings, printed when main starts */
    struct CtWarn { std::string msg, file; int line; bool fatal; const Node *endBlock = nullptr; };
    /* D299f: an END block registers at program start (perl compiles it), at
       its place among the compile-time warnings: one block per END */
    std::unordered_map<const Node *, llvm::BasicBlock *> endRegBB_;
    std::vector<CtWarn> ctWarnings_;
    std::unordered_set<const Node *> openPredeclared_;   /* elsif (open my $fh ...) hoisted */
    void collectCompileWarnings(const Node &program);
    llvm::Value *defaultUnderscore();
    void emitIncWarn(llvm::Value *pv, const char *op, int line);
    void emitFatalNext(bool fatal);
    void emitExecSite(int line);   /* #11: system/exec failure warning site */
    llvm::Value *emitStatArray(const Node &n);   /* #11 */
    void instrumentRecursion(llvm::Function *fn, const Node &sub);
    /* D348: match-state ($1..$n / %+ / $& / $` / $') save at sub entry,
       restore-to-entry-depth before every ret (gated on scanMatchGlobalUse). */
    void instrumentMatchSaveRestore(llvm::Function *fn);
    std::unordered_map<std::string, llvm::GlobalVariable *> recursionDepth_;
    void emitSprintfWarnCtx(const char *op, int line);
    void emitFhWarn(llvm::Value *fh, const char *op, const std::string &name, bool lexical, int line);
    WarnState warn_;
    WarnState defaultWarn_;   /* every file's starting state (-w: all on) */
    std::vector<WarnState> warnStack_;
    std::unordered_map<const Node *, WarnState> subWarn_;
    std::unordered_map<std::string, WarnState> warnFiles_;   /* per source file */
    std::unordered_map<const Node *, std::string> subFile_;   /* a named sub's source file */
    llvm::Value *warnFileGV();
    std::string warnFile_;
    const char *matchOp_ = "pattern match (m//)";   /* emitMatchSubject's op name */
    std::unordered_map<std::string, std::string> ourPkg_;   /* D299d: `our` name -> package */
    static void applyWarnings(const Node &n, WarnState &w);
    void collectSubWarnings(const Node &program);
    void emitWarnArg(llvm::Value *pv, const Node *operand, const char *op, int line,
                     bool sole, bool numeric);
    std::vector<std::unique_ptr<Node>> synthNodes_;   /* D299: nodes codegen builds (kept alive) */
    bool noTieSync_ = false;       /* emitArrayPtr: skip the tied-array sync */
    std::unordered_set<std::string> escapedCtrs_; /* lexical containers never freed */
    std::unordered_map<const Node *, std::unordered_set<std::string>> escapedCtrsByFn_;
    std::unordered_set<const Node *> ctrFnBodies_;
    std::unordered_set<const Node *> ctrFnWithClosure_;
    std::unordered_map<const Node *, std::unordered_set<std::string>> ctrCapturedByFn_;
    std::unordered_set<std::string> ctrCapturedAny_;
    std::unordered_set<llvm::Value *> ctrSlotShared_;   /* refcounted container slots */
    std::unordered_map<llvm::Value *, unsigned> declSeq_; /* declaration order (captures) */
    unsigned declSeqCounter_ = 0;
    unsigned evalSubCounter_ = 0;          /* eval-defined closure subs */
    llvm::Function *destructFn_ = nullptr;   /* __perlc_destruct (D290) */
    /* main program's file-scope `my` globals in declaration order: (slot, kind 0/1/2) */
    std::vector<std::pair<llvm::Value *, int>> mainLexicals_;
    std::unordered_set<std::string> mainKeep_;   /* names a named sub / END uses */
    std::unordered_set<llvm::Value *> evalClearSlots_;  /* D290 eval-only capture cells */
    std::unordered_set<llvm::Value *> captureSlots_;    /* closure capture allocas */
    std::unordered_set<llvm::Value *> evalDetachSlots_; /* D298 detach lists */
    /* D299: the perl_cleanup_push of a scalar lexical, by its slot; an
       eval-only detach/clear inserts its own die-unwind entry after it */
    std::unordered_map<llvm::Value *, llvm::Instruction *> cleanupPushOfSlot_;
    std::pair<llvm::Value *, llvm::Instruction *> lastTrackPush_{nullptr, nullptr};
    void pushEvalUnwindEntry(llvm::Value *varSlot, llvm::Value *entrySlot, int kind);
    bool aliasArgs_ = false;                            /* D292: fillCallArgs passes cells */
    std::unordered_set<const Node *> pinnedCtrDecls_;   /* D294: kept alive by a named sub */
    std::unordered_map<llvm::BasicBlock *, llvm::Value *> loopLocalDepth_;   /* D295 */
    std::unordered_map<const Node *, bool> fnHasLocal_;
    /* D296: block lexicals a named sub in the same block uses */
    std::unordered_map<const Node *, llvm::GlobalVariable *> blockStaticGv_;
    std::unordered_map<const Node *, std::vector<const Node *>> blockStaticBySub_;
    std::unordered_set<std::string> blockStaticScalarNames_;
    std::unordered_map<const Node *, char> blockStaticSigil_;
    /* D299: a block lexical inside a named sub's body: the nested named sub
       sees its FIRST instance (perl's "will not stay shared"); the flag
       records that the first execution took the pre-made cell/container */
    std::unordered_map<const Node *, llvm::GlobalVariable *> blockStaticTaken_;
    std::vector<std::unique_ptr<Node>> pendingEvalNodes_;  /* keep desugared eval nodes alive */
    std::unordered_map<llvm::Value *, bool> ctrSlotIsHash_; /* scope slot -> is hash */
    const Node *programRoot_ = nullptr;
    const Node *ctrFnOverride_ = nullptr; /* anon sub body being emitted */
    bool noTieFetch_ = false;
    bool inTieRmw_ = false;
    llvm::Value *emitTieContainer(const Node &n, bool &isHash);
    void pushListOrScalar(llvm::Value *arr, llvm::Value *v);
    llvm::Value *derefTemp(llvm::Value *ref, bool isHash);
    void freeScopeEntry(llvm::Value *v);
    llvm::Instruction *registerCleanup(llvm::Value *p, int kind);
    void noteMainLexical(llvm::Value *slot, int kind, const std::string &nm, bool lexical);
    void freeScopeEntries(const std::vector<llvm::Value *> &entries);
    bool pushAliasArg(llvm::Value *argsArr, const Node &arg);
    void noteLoopLocalDepth(llvm::BasicBlock *loopExit);
    void collectBlockStatics(const Node &program);
    void declareBlockStatics(const Node &sub);
    llvm::Value *emitSliceCells(const Node &n);
    llvm::Value *pickByCtx(llvm::Value *isList, llvm::Value *listResult, llvm::Value *scalarResult);
    void noteEvalOnlyCapture(const std::string &nm, llvm::Value *cell);
    void noteEvalDetach(const std::string &nm, llvm::Value *closure, size_t idx);
    void truncateCleanup(size_t from);
    bool dieCleanup_ = false;                       /* program can catch a die */
    std::unordered_set<llvm::Value *> cleanupMarkers_; /* cleanup-depth slots in pvScopes_ */
    void emitLoopJump(const Node &n, bool isLast);
    void emitLoopScopeCleanup(llvm::BasicBlock *loopExit);
    std::unordered_map<llvm::BasicBlock *, size_t> loopExitDepth_; /* pvScopes_ depth at loop entry */
    std::unordered_map<llvm::BasicBlock *, int> loopDoFrames_;     /* D299: doFrameDepth_ at loop entry */
    std::string pendingBareLabel_; /* label of the bare block about to be emitted */
    void trackLexicalContainer(const std::string &nm, llvm::Value *ctr, bool isHash,
                               const Node *decl = nullptr);
    llvm::Value *emitTieRawCell(const Node &n);
    /* List ownership. isFreshArrayValue: v is a PerlArray* this site just
       built (a call to a known array-building runtime function) and not a
       declared array variable. ownListArray copies a borrowed array (a
       named @arr, @$ref, @_) so a list result owns its array.
       extendFromList appends src to dst and frees src when it is fresh
       (moving its elements instead of cloning them). */
    bool isFreshArrayValue(llvm::Value *v) const;
    llvm::Value *listScalarValue(const Node &e, llvm::Value *av);
    llvm::Value *ownListArray(llvm::Value *av);
    void extendFromList(llvm::Value *dst, llvm::Value *src);
    void pushExprValue(llvm::Value *arr, const Node &e);
    const Node *tieRmwTarget(const Node &n) const;
    llvm::Value *emitBinOp(const Node &n);
    llvm::Value *emitI64OverflowCheckedBinOp(const Node &n); /* D103: plus/minus/mul only */
    /* D132: emitBinOp's F64 fast path guard for + - * with a scalar-variable
       operand — branches on perl_is_bigint_pv(operand PV*) at runtime and
       falls back to the boxed D103-aware runtime op when either operand is
       BigInt-tagged. Common non-BigInt path keeps identical instructions. */
    llvm::Value *emitF64BinOpWithBigIntGuard(const Node &n);
    llvm::Value *emitShortCircuitRhs(const Node &rhsNode); /* ||/&& RHS: real control-flow for `or return`/`and return` (D8a) */
    bool isCallLikeForContext(const Node &n); /* D12: safe to propagate outer list context into this node's own call */
    const Node *bareFhPrintCandidate(const Node &n); /* D153: print WORD ARGS maybe-filehandle */
    void emitBareFhPrintProbe(const Node &n);
    bool inBareFhProbe_ = false;
    bool isExplicitListKind(const Node &n);   /* unambiguously list-producing, so expand via emitArrayPtr in print/say/sprintf arg collection */
    llvm::Value *collectTernListBranch(const Node &branch, llvm::BasicBlock *endBB); /* D198: list-context `?:` branch collection (see emitArrayPtr) */
    llvm::Value *emitCall(const Node &n);
    void fillCallArgs(llvm::Value *argsArr, const Node &n);
    void flattenArgInto(llvm::Value *argsArr, const Node &arg);
    void collectGotoLabels(const Node &n);
    llvm::BasicBlock *labelBB(const std::string &name);
    llvm::Value *emitLValue(const Node &n); /* returns alloca */
     /* Recursively resolve (autovivifying every missing intermediate level)
        the container that `node` — a chain of HashElem/ArrayElem/ArrowDeref
        subscripts — refers to. `wantHash` says whether the container at
        node's own level should end up a PerlHash* (true) or PerlArray*
        (false), i.e. what the *next* outer subscript needs. Returns nullptr
        if the root variable isn't found. Used for $h{a}{b}{c}=val chains of
        arbitrary depth (2-level chains happened to work before because they
        bottom out directly at a HashElem/ArrayElem; 3+ levels didn't, because
        the base of the outer ArrowDeref is itself another ArrowDeref, which
        wasn't recursed into). */
     llvm::Value *emitAutovivContainer(const Node &node, bool wantHash);
     /* D352: read-only (non-destructive) counterpart used for slice bases —
        autovivifies undef levels but never replaces a defined non-ref value
        (perl dies on a slice through a non-ref; perlc stays lenient without
        destroying data).  See the definition for the cell-based mechanism. */
     llvm::Value *emitAutovivContainerRO(const Node &node, bool wantHash);
     /* D353: autovivify a slice-WRITE base over the full chain (container roots
        via emitAutovivContainer; ScalarVar/DerefScalar roots via the cell helper,
        which autovivifies the scalar itself).  wantHash: hash slice -> HASH,
        array slice -> ARRAY.  nullptr when the root is not autovivifiable. */
     llvm::Value *emitSliceWriteAutoviv(const Node &refNode, bool wantHash);
     /* D50: emit `$ref->[i] = val` or `$ref->{k} = val` for scalar-ref-rooted
        chains with at least one array-index level.  Uses _from_scalar helpers
        that safely handle FLAT_ARRAY/FLOAT_PAIR.  `targetIsHash` says whether
        the final ArrowDeref is a hash-key (true) or array-index (false). */
     llvm::Value *emitScalarRootedAutovivAssign(const Node &chain, bool targetIsHash, llvm::Value *rhs,
                                                 llvm::Value *finalIdx = nullptr);
     void   emitSub(const Node &n);

    llvm::Value *callRT(const std::string &name,
                        std::initializer_list<llvm::Value *> args);
    llvm::Value *perlUndef();
    llvm::Value *perlInt(long long v);
    llvm::Value *perlFloat(double v);
    llvm::Value *perlStr(const std::string &s);

    bool isOwnedTemp(llvm::Value *v);
    /* 2026-11-04: a Value* returned by emitExpr that is one of the my-var
       PVs tracked for freeing in an active scope (pvScopes_). Such values
       must NOT be treated as transferable owned temps — the scope exit
       (popScope/emitScopeCleanup) will free the cell, so a return/assign in
       call-result position still needs its defensive clone. */
    bool isTrackedPv(llvm::Value *v);
    void freeIfOwned(llvm::Value *v);

    llvm::Value *lookupFloatVar(const std::string &name);
    void         declareFloatVar(const std::string &name, llvm::Value *alloca);
    bool         canEmitF64(const Node &n);
    llvm::Value *emitExprF64(const Node &n);
    llvm::Value *boxF64(llvm::Value *dbl);

    llvm::Value *lookupIntVar(const std::string &name);
    void         declareIntVar(const std::string &name, llvm::Value *alloca);
    llvm::Value *lookupDerefAV(const std::string &name);   /* cached PerlArray* for array-ref @_ args */
    void         declareDerefAV(const std::string &name, llvm::Value *alloca);
    llvm::Value *lookupRowAV(const std::string &outerVar, const std::string &idxVar);
    void         declareRowAV(const std::string &outerVar, const std::string &idxVar, llvm::Value *alloca);
    llvm::Value *lookupFlatRow(const std::string &outerVar, const std::string &idxVar);
    void         declareFlatRow(const std::string &outerVar, const std::string &idxVar, llvm::Value *alloca);
    bool         canEmitI64(const Node &n);
    llvm::Value *emitExprI64(const Node &n);
    llvm::Value *boxI64(llvm::Value *iv);
    /* Alloca in the current function's entry block. LLVM allocas that are
       not in entry are dynamic stack allocations: at -O0 clang never
       reuses the slot, so an alloca inside a hot loop grows the stack
       every iteration (mbs fill_z inlined cplx: SIGSEGV in perl_mul). */
    llvm::AllocaInst *createEntryAlloca(llvm::Type *ty, llvm::Value *arraySize,
                                        const llvm::Twine &name);
    llvm::Value *emitFlooredMod(const Node &n, llvm::Value *lv, llvm::Value *rv); /* Perl % semantics, not C's truncating SRem; D199 tail: zero-divisor die carries the source line */
    void emitDivZeroGuard(const Node &n, llvm::Value *rv); /* unboxed `/`: branch to a catchable zero-divisor die */
    llvm::Function *getDivZeroDieFn();   /* shared per-module cold die helper for the guard */
    std::map<std::string, llvm::Function *> divZeroDieFns_;
    llvm::Value *srcFileGV();            /* D199 tail: cached source-file path global for boxed / % dies */
    llvm::Value *sourceFileGv_ = nullptr;
    llvm::Value *tryEmitI1Cond(const Node &n);  /* i1 for int comparisons / boolean =~, else nullptr */
    /* Stage 34: llvm.loop.vectorize.width=4 hint on counted unboxed i64/f64
       loops. innerUnroll keeps Stage 28's unroll+interleave on nested loops. */
    void attachCountedLoopMD(llvm::Instruction *backBr, bool innerUnroll, bool vectorize);
    bool stmtIsUnboxedNumeric(const Node &n);
    bool cforIsCountedNumeric(const Node &n);
    bool emitUnboxedNumericVoid(const Node &n); /* store-only; no boxI64/boxF64 */
    llvm::Value *emitPromotedF64(const Node &n); /* emitExprF64, or SIToFP of i64 */
    /* Stage 35 packed complex rows */
    const CplxPairSlots *lookupPairSlots(const std::string &name) const;
    CplxPairSlots *ensurePairSlots(const std::string &name);
    bool tryLoadCplxPairF64(llvm::Value *rowPv, llvm::Value *idx,
                            llvm::Value *&re, llvm::Value *&im);
    bool tryBindCplxPair(const std::string &nm, const Node &rhs);
    bool tryStoreCplxPair(llvm::Value *rowPv, llvm::Value *idx,
                          llvm::Value *re, llvm::Value *im);
    bool isPackedPairRhs(const Node &n);
    bool emitPackedPairComponents(const Node &n, llvm::Value *&re, llvm::Value *&im);
    bool tryEmitPackedPairAssign(const Node &n);
    llvm::Value *emitRegexMatchBool(const Node &n); /* i32 0/1; installs $&/$1 if needed */
    llvm::Value *emitMatchSubject(const Node &n);   /* emitExpr, skip D105 promote on the cell */
    llvm::Value *emitIdx(const Node &n);        /* i64 array index without boxing */

    /* D56: emit a warn call for use of an undef value at this location */
    void emitWarnUninitialized(const char *context, llvm::Value *pv, int line);

    /* Hash key dispatch: use _str variant for literal keys, _sv for dynamic */
    llvm::Value *emitHashGetRef(llvm::Value *hv, const Node &keyNode);
    llvm::Value *emitHashLValueRef(llvm::Value *hv, const Node &keyNode);
    /* D346: resolve an in-place-mutation subject (4-arg substr replace) to a
       writable PerlValue* cell. A hash element reached by arrow deref
       ($ref->{k}) is cloned by the plain read path, so an in-place mutation
       of it would be lost; resolve a writable lvalue slot instead. Every
       other shape (scalar var, named hash/array element) already yields a
       stable cell from emitExpr. */
    llvm::Value *emitInPlaceSubject(const Node &n);
    void         emitHashSet(llvm::Value *hv, const Node &keyNode, llvm::Value *val);
    llvm::Value *emitHashExists(llvm::Value *hv, const Node &keyNode);
    llvm::Value *emitHashDelete(llvm::Value *hv, const Node &keyNode);
};
