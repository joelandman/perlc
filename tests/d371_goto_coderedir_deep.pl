# D371 deep: coderedir (`goto &{ EXPR }`) with OWNED (fresh) targets — hash
# deref, array deref, nested hash deref — which previously segfaulted because
# emitStmt's coderedir case freed the target (freeIfOwned) BEFORE the call.
# Also a lexical (non-owned) target regression check.
sub named { return "named\n"; }

# (1) hash-deref target
my $holders = { fn => \&named };
sub via_hash { my $h = shift; goto &{ $h->{fn} }; }
print via_hash($holders);

# (2) array-deref target
my $arr = [ \&named ];
sub via_array { my $a = shift; goto &{ $a->[0] }; }
print via_array($arr);

# (3) nested hash-deref target
my $deep = { a => { b => \&named } };
sub via_deep { my $d = shift; goto &{ $d->{a}{b} }; }
print via_deep($deep);

# (4) lexical (non-owned) target — regression, was always fine
sub via_lex { my $r = \&named; goto &{ $r }; }
print via_lex();

# (5) the target returns a value that propagates through the goto frame
sub rets { return "returned\n"; }
my $h2 = { f => \&rets };
sub via_ret { my $h = shift; goto &{ $h->{f} }; }
print via_ret($h2);