# D376 deep: a `require` nested in a sub body (or any block) is LAZY in
# real perl — the required module's top-level code runs when the require
# executes, not at program start, and a conditional require only loads the
# module when the condition allows. D246 eagerly inlined+hoisted sub-nested
# requires to the front of the module's top-level code, so a lazily-required
# module's top-level side effects ran at program start — before the code that
# sets up its dependencies, and before real perl would run them at all.
#
# CPAN's chain hit exactly this: FirstTime.pm's
# `sub init { ... unless ($CPAN::VERSION) { require CPAN::Nox; } }` hoisted
# Nox.pm's `$CPAN::META->has_inst(...)` warmup calls to the front of CPAN.pm's
# top-level code — before CPAN.pm:650 `$META ||= CPAN->new` set $CPAN::META —
# so Nox.pm:14 died on an undef $CPAN::META (real perl never loads Nox there:
# the require is conditional and CPAN.pm is loaded, so $CPAN::VERSION is
# truthy). MVP #11, reached via /usr/bin/cpan.
#
# Fix: sub-nested requires are left as runtime requires — the parser compiles
# `require X;` to perl_runtime_require, which do-lib-loads the module on
# demand (matching perl's lazy semantics). This test checks:
#   - the module's top-level print fires when the require runs (AFTER "start"),
#     not at program start;
#   - a second require of the same module is a no-op (top-level runs once);
#   - a conditional require (`unless ($SKIP)`) only loads the module when the
#     condition allows (CPAN's exact pattern).
# The module's top-level side effects are observed via stdout prints and sub
# calls (both visible across the do-lib boundary); package-variable reads of a
# do-lib'd module are a separate known limitation, not exercised here.
use strict;
BEGIN { unshift @INC, 'tests/lib'; }
our $SKIP = 0;

print "start\n";
sub loadit {
    require D376::LazyMod;
    return D376::LazyMod::marker();
}
print "r1=", loadit(), "\n";
print "r2=", loadit(), "\n";    # second require: no-op, no re-print

sub maybe_load {
    unless ($SKIP) {
        require D376::CondMod;
    }
    return "done";
}
print "a=", maybe_load(), "\n";   # SKIP=0 -> loads CondMod (prints)
$SKIP = 1;
print "b=", maybe_load(), "\n";   # SKIP=1 -> skipped (no print)