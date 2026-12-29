use strict; use warnings;
use POSIX;
use Cwd;
# POSIX::getcwd — the realworld-survey gap was "Undefined subroutine
# &POSIX::getcwd called" (helpztags). On success it is the cwd string, equal to
# Cwd::getcwd(); on the failure path it returns undef rather than dying (the
# difference from Cwd::getcwd). Properties are cwd-independent.
my $p = POSIX::getcwd();
print "defined=",  (defined $p ? "y" : "n"), "\n";
print "eq_cwd=",   ($p eq Cwd::getcwd() ? "y" : "n"), "\n";
print "absolute=", (substr($p, 0, 1) eq "/" ? "y" : "n"), "\n";
print "stable=",   (POSIX::getcwd() eq $p ? "y" : "n"), "\n";
print "not_ref=",  (ref($p) ? "ref" : "scalar"), "\n";
my @one = POSIX::getcwd();
print "list=",     (scalar(@one) == 1 && $one[0] eq $p ? "y" : "n"), "\n";
# a qualified call in a condition / concatenation position resolves too
print "concat=",   (("x" . POSIX::getcwd()) =~ /^x\// ? "y" : "n"), "\n";