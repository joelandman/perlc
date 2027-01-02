package D376::CondMod;
# D376 test module for the conditional-require case (CPAN's real pattern:
# `unless ($CPAN::VERSION) { require CPAN::Nox; }`). Its top-level print
# fires only when (and if) the module is actually loaded.
print "CondMod TOPLEVEL\n";
sub flag { return "cond-ok"; }
1;