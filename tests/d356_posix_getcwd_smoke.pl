use strict; use warnings;
use POSIX;
# POSIX::getcwd returns the cwd as a plain string, or undef on failure — it does
# not die (unlike Cwd::getcwd). The observable properties below are cwd-
# independent, so they are byte-comparable between the two interpreters.
my $cwd = POSIX::getcwd();
print "defined=",  (defined $cwd ? "y" : "n"), "\n";
print "absolute=", (defined $cwd && substr($cwd, 0, 1) eq "/" ? "y" : "n"), "\n";
print "not_ref=",  (ref($cwd) ? "ref" : "scalar"), "\n";