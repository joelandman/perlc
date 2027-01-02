# D376 smoke: a `require` nested in a sub body is LAZY in real perl — the
# required module's top-level code runs when the require executes, not at
# program start. D246 eagerly inlined+hoisted sub-nested requires, running
# the module's top-level side effects at program start — before the code
# that sets up its dependencies, and before real perl would run them at all
# (CPAN's FirstTime.pm `sub init { ... unless ($CPAN::VERSION) { require
# CPAN::Nox; } }` hoisted Nox.pm's `$CPAN::META->has_inst(...)` warmup to
# the front of CPAN.pm's top-level code — before CPAN.pm:650 set
# $CPAN::META — a hard die, MVP #11, reached via /usr/bin/cpan). Fix:
# sub-nested requires are left as runtime requires (perl_runtime_require
# do-lib-loads the module on demand). The module's top-level print must
# appear AFTER "before" (when the require runs), not before it.
use strict;
BEGIN { unshift @INC, 'tests/lib'; }
print "before\n";
sub useit {
    require D376::LazyMod;
    return D376::LazyMod::marker();
}
print "result=", useit(), "\n";