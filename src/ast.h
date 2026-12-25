#pragma once
#include <memory>
#include <string>
#include <vector>

/* ── node kinds ─────────────────────────────────────────────────────────── */
enum class NK {
    /* literals */
    IntLit, FloatLit, StringLit, UndefLit,
    /* variables */
    ScalarVar, ArrayVar, HashVar,
    /* array/hash element access */
    ArrayElem,   /* $arr[idx] */
    HashElem,    /* $hash{key} */
    /* expressions */
    BinOp, UnaryOp, Assign, CompoundAssign,
    Call,           /* func(args) */
    InterpolatedStr,/* "hello $name" */
    ArrayLit,       /* (1,2,3) in list context */
    /* statements */
    ExprStmt, Block, FlatBlock,  /* FlatBlock emits without pushing a scope */
    My, Our,
    If,             /* if/elsif/else */
    While,
    DoWhile,        /* do { body } while/until (cond) – body runs first */
    For,            /* C-style for */
    Foreach,
    Last, Next, Return, Goto, LabelStmt,
    PrintStmt, SayStmt, PrintfStmt, SprintfFunc,
    /* file I/O */
    Readline,   /* <$fh>  – sval = var name ("" or "STDIN"/"STDERR") */
    OpenFunc,   /* open   – name=fhvar, sval="my"/"", args=[mode,file] or [modeFile] */
    CloseFunc,  /* close  – left = fh expr */
    EofFunc,    /* eof    – left = fh expr */
    DieStmt,    /* die    – left = msg expr */
    UnlinkFunc, /* unlink – args = filenames */
    SubDef,
    UseStmt,
    /* builtins that look like functions */
    PushStmt, PopExpr, ShiftExpr, UnshiftStmt,
    ScalarFunc, DefinedFunc, UndefFunc, /* undef $var / undef @arr / undef %h */
    /* hash builtins */
    KeysFunc, ValuesFunc, ExistsFunc, DeleteFunc,
    SortFunc,
    /* string/array builtins */
    ChompFunc, LengthFunc, SubstrFunc, JoinFunc, SplitFunc,
    UnshiftStmt2,  /* unshift @arr, val,... */
    /* math builtins */
    AbsFunc, IntFunc, SqrtFunc,
    /* string case / search / conversion builtins */
    UcFunc, LcFunc, UcfirstFunc, LcfirstFunc,
    IndexFunc, RindexFunc,
    ChrFunc, OrdFunc, HexFunc, OctFunc,
    /* list builtins */
    ReverseFunc, MapFunc, GrepFunc,
    SpliceFunc,   /* splice(@arr, off[, len[, repl...]]) – name=arr, args=[off,len,repl...] */
    /* slices */
    ArraySlice,   /* @arr[0,1,2]    – name=arr,  args=indices */
    HashSlice,    /* @hash{'a','b'} – name=hash, args=keys */
    /* I/O / system */
    WarnStmt,     /* warn EXPR      – left=msg */
    SystemFunc,   /* system(cmd)    – left=cmd */
    BacktickExpr, /* `cmd`          – left=cmd-expr */
    FileTestOp,   /* -e/-f/etc.     – sval=flag-char, left=path */
    /* references */
    RefScalar,    /* \$x        – left = ScalarVar          */
    RefArray,     /* \@arr      – name = array name         */
    RefHash,      /* \%h        – name = hash name          */
    AnonArray,    /* [list]     – args = elements           */
    RepeatArray,  /* [expr] x N – args=[elem], ival=N (FLAT_ARRAY) */
    AnonHash,     /* {k=>v,...} – args = flat k,v list      */
    DerefScalar,  /* $$ref      – left = ref expr           */
    DerefArray,   /* @$ref      – left = ref expr           */
    DerefHash,    /* %$ref      – left = ref expr           */
    ArrowDeref,   /* $r->[i] or $r->{k} – left=base, right=subscript, sval="array"/"hash" */
    PostfixDeref, /* $r->@* / $r->%* / $r->$* / $r->@[LIST] / $r->%{LIST}
                     left = ref expr, sval = "all_array" / "all_hash" / "scalar"
                                          / "slice_array" / "slice_hash"   */
    RefFunc,      /* ref($x)    – left = expr               */
    /* regex */
    Range,        /* lo..hi             – left=lo, right=hi                           */
    RegexMatch,   /* $s =~ /pat/flags  – left=str, sval=pat, name=flags, ival=1 if !~ */
    RegexMatchExpr, /* W28: $s =~ EXPR – left=str, right=pattern expr, ival=1 if !~ */
    QrRegex,      /* qr/pat/flags – compiled-pattern VALUE; sval=pat, name=flags */
    LocalGlob,    /* W29: local *_ = ... — localize the glob's scalar slot (global $_ for *_); name=glob name */
    RegexMatchInterp, /* $s =~ /pat-with-$vars/ – left=str, right=pattern interp AST,
                         name=flags, ival=1 if !~ (pattern built at runtime) */
    SymbolicDeref,  /* W22: ${EXPR} – left=name expr; read or lvalue of global named by string */
    RegexSubst,   /* $s =~ s/p/r/flags – left=lval, sval=pat, name=repl\x01flags      */
    CaptureVar,   /* $1..$9            – ival=n                                        */
    /* code references */
    AnonSub,      /* sub { BLOCK }     – body=block, name=generated-fn-name           */
    CallCodeRef,  /* $f->(args)        – left=code-ref expr, args=arg list            */
    RefSub,       /* \&name or &name   – name=subname                                 */
    /* eval */
    EvalBlock,    /* eval { BLOCK }    – body=block                                   */
    DollarAt,     /* $@                – the eval error variable                      */
    /* tr/y */
    TrOp,         /* $s =~ tr/a/b/flags – left=str, sval=search\x01replace\x01flags  */
    /* OOP */
    PackageStmt,  /* package Foo;      – sval=package_name (parser sets currentPackage_) */
    BlessFunc,    /* bless $ref, $cls  – left=ref, right=class_expr                   */
    MethodCall,   /* $obj->method(args)– left=obj, sval=method, args=extra_args;
                     name=callerPkg when sval starts with "SUPER::"                  */
    SetIsa,       /* use parent 'Base' – name=child_pkg, sval=parent_pkg              */
    LocalStmt,    /* local $x [= expr] – name=var_name, left=init(opt)               */
    LocalArray,   /* local @arr [= expr] – name=arr_name, left=init(opt)             */
    LocalHash,    /* local %h   [= expr] – name=hash_name, left=init(opt)            */
    LocalHashSlice,/* local @h{KEYS} [= vals] / local @{$r}{KEYS} [= vals] —
                     per-element local; name=hash_name (empty for the deref
                     form), cond=base-ref expr (deref form), args=key exprs,
                     left=value-list expr (opt; absent or short -> undef)   */
    StateDecl,    /* state $x [= expr] – name=var_name, left=init(opt)               */
    WantarrayFunc,/* wantarray()       – no children                                  */
    CallerFunc,   /* caller()          – no children                                  */
    BeginBlock,   /* BEGIN { BLOCK }   – body=block                                   */
    EndBlock,     /* END   { BLOCK }   – body=block                                   */
    /* filesystem */
    ChdirFunc,    /* chdir(path)       – left=path                                    */
    MkdirFunc,    /* mkdir(path[,mode])– left=path, right=mode(opt)                   */
    RmdirFunc,    /* rmdir(path)       – left=path                                    */
    RenameFunc,   /* rename(old,new)   – left=old, right=new                          */
    ChmodFunc,    /* chmod(mode,@files)– left=mode, args=files                        */
    /* directory I/O */
    OpendirFunc,  /* opendir(DH,path)  – name=dh_var, left=path                      */
    ReaddirFunc,  /* readdir(DH)       – name=dh_var                                  */
    ClosedirFunc, /* closedir(DH)      – name=dh_var                                  */
    /* file / filesystem (Tier 2) */
    SeekFunc,    /* seek($fh,off,wh) – args=[fh,off,whence]                */
    TellFunc,    /* tell($fh)        – left=fh                             */
    BinmodeFunc, /* binmode($fh)     – left=fh, right=disc(opt)            */
    StatFunc,    /* stat(PATH)       – left=expr; returns 13-element list  */
    LstatFunc,   /* lstat(PATH)      – like stat but via lstat()           */
    GlobFunc,    /* glob(PATTERN)    – left=pattern; returns filename list  */
    /* Tier 3 file / misc builtins */
    ReadFunc,    /* read($fh,$buf,$n[,$off]) – args=[fh,bufvar,n,off]       */
    FilenofFunc, /* fileno($fh)      – left=fh                              */
    TruncateFunc,/* truncate($fh,$len)– left=fh, right=len                  */
    EachFunc,    /* each %hash       – name=hash_name; returns (k,v) pair   */
    PosFunc,     /* pos($str)        – left=str (opt, else $_)              */
    RequireStmt, /* require Module   – sval=module_name                     */
    DoFile,      /* do EXPR          – left=filename expr                   */
    Redo,        /* redo             – no children                          */
    GetpidFunc,  /* getpid()         – no children; returns $$              */
    LockStmt,    /* lock(EXPR)       – sval="scalar"/"array"/"hash", name=var */
    CondWait,    /* cond_wait($v)    – left=shared var expr                 */
    CondSignal,  /* cond_signal($v)  – left=shared var expr                 */
    CondBcast,   /* cond_broadcast($v) – left=shared var expr               */
    TieStmt,     /* tie $var, CLASS, args... – args=[class, extra_args]    */
    UntieStmt,   /* untie $var           – left=var expr                    */
    /* time / randomness / sleep */
    RandFunc,     /* rand [MAX]        – left=max (opt)                               */
    SrandFunc,    /* srand [SEED]      – left=seed (opt)                              */
    TimeFunc,     /* time()            – no children                                  */
    LocaltimeFunc,/* localtime [TIME]  – left=time (opt); sval="scalar" if scalar ctx */
    GmtimeFunc,   /* gmtime [TIME]     – left=time (opt)                              */
    SleepFunc,    /* sleep SECS        – left=secs                                    */
    AlarmFunc,    /* alarm SECS        – left=secs                                    */
    /* List::Util */
    SumFunc,      /* sum LIST          – args=list                                    */
    MinFunc,      /* min LIST          – args=list                                    */
    MaxFunc,      /* max LIST          – args=list                                    */
    UniqFunc,     /* uniq LIST         – args=list                                    */
    FirstFunc,    /* first { BLOCK } LIST – body=block, args=list; uses $_            */
    AnyFunc,      /* any   { BLOCK } LIST – body=block, args=list; uses $_            */
    AllFunc,      /* all   { BLOCK } LIST – body=block, args=list; uses $_            */
    NoneFunc,     /* none  { BLOCK } LIST – body=block, args=list; uses $_            */
    ReduceFunc,   /* reduce { BLOCK } LIST – body=block, args=list; uses $a/$b        */
    /* D95: FLAT_ARRAY row construction */
    FlatFillPair, /* flat_fill_pair(re,im,re_stride,im_stride,count) → FLAT_ARRAY     */
    /* pack/unpack */
    PackFunc,     /* pack FORMAT, args...   – sval=format, args=data               */
    UnpackFunc,   /* unpack FORMAT, string  – sval=format, left=string expr         */
    /* D56: warnings pragma */
    WarningsStmt, /* use warnings / no warnings – sval="enable" or "disable", name="uninitialized" or "" */
    /* D97: use overload — args = flat list of (op_str, method_name) pairs;
       name = current package (where the overload is being declared) */
    OverloadStmt,
    /* format / write */
    FormatDecl,   /* format NAME = … .          – name=format_name,
                                  args=[FieldNode, …] each:
                                    sval=picture_line_text
                                    args=[var_expr, …]           */
    WriteStmt,    /* write; / write NAME;       – name=optional target FH
                                  args=[var_expr, …] (from format's var line) */
    /* typeglob */
    Typeglob,     /* *name            – name=glob name                          */
};

struct Node;
using NodePtr  = std::unique_ptr<Node>;
using NodeList = std::vector<NodePtr>;

extern NodePtr nodeClone(const Node &n);

struct IfBranch {
    NodePtr cond;   /* nullptr = else branch */
    NodePtr body;
};

struct Node {
    NK   kind;
    int  line = 0;

    /* literal values */
    long long   ival = 0;
    double      fval = 0.0;
    std::string sval;

    /* variable / function name */
    std::string name;

    /* children */
    NodePtr            left, right, cond, body, init, step;
    NodePtr            contBlock; /* `while/for/foreach ... continue BLOCK` */
    NodeList           args;      /* call args, print args, array elements */
    std::vector<IfBranch> branches; /* if/elsif/else */

    /* sub definition */
    std::vector<std::string> params;

    /* deep clone this node and all children */
    NodePtr clone() const;
};

/* ── helpers ────────────────────────────────────────────────────────────── */
inline NodePtr makeInt(long long v, int line = 0) {
    auto n = std::make_unique<Node>(); n->kind = NK::IntLit; n->ival = v; n->line = line; return n;
}
inline NodePtr makeFloat(double v, int line = 0) {
    auto n = std::make_unique<Node>(); n->kind = NK::FloatLit; n->fval = v; n->line = line; return n;
}
inline NodePtr makeStr(std::string s, int line = 0) {
    auto n = std::make_unique<Node>(); n->kind = NK::StringLit; n->sval = std::move(s); n->line = line; return n;
}
inline NodePtr makeBin(std::string op, NodePtr l, NodePtr r, int line = 0) {
    auto n = std::make_unique<Node>(); n->kind = NK::BinOp; n->sval = std::move(op);
    n->left = std::move(l); n->right = std::move(r); n->line = line; return n;
}
inline NodePtr makeUnary(std::string op, NodePtr operand, int line = 0) {
    auto n = std::make_unique<Node>(); n->kind = NK::UnaryOp; n->sval = std::move(op);
    n->left = std::move(operand); n->line = line; return n;
}
inline NodePtr makeScalar(std::string name, int line = 0) {
    if (name == "main::0" || name == "::0") name = "0";   /* D299h: $main::0 is $0 */
    auto n = std::make_unique<Node>(); n->kind = NK::ScalarVar; n->name = std::move(name); n->line = line; return n;
}
inline NodePtr makeBlock(NodeList stmts, int line = 0) {
    auto n = std::make_unique<Node>(); n->kind = NK::Block; n->args = std::move(stmts); n->line = line; return n;
}
