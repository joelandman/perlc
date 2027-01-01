# D371 smoke: coderedir (`goto &{ EXPR }`) with an OWNED (hash-deref) target.
# Before this fix, emitStmt's coderedir case ran `freeIfOwned(ref)` BEFORE
# perl_call_code_ref, so an owned target (a hash/array deref, which isOwnedTemp
# treats as a fresh value) was freed and then dereferenced by the call — a
# use-after-free segfault. The ref is now freed AFTER the call via
# perl_free_unless_returned, matching NK::CallCodeRef.
sub named { return "named\n"; }
my $holders = { fn => \&named };
sub via_hash { my $h = shift; goto &{ $h->{fn} }; }
print via_hash($holders);