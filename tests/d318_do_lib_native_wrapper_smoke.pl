use strict;
use warnings;

# D318 regression: `do FILE` of a module that takes a native function as a
# code value must return the module's trailing `1;`, not undef.
#
# perlc synthesises __PERLC_NATIVE__::M::f wrapper subs for native functions
# taken as code values (\&M::f). They used to be appended AFTER the file's
# own trailing `1;`, which made a SubDef the program's last statement; a
# declaration yields no value (real perl: `do FILE` on `1; sub f{}` is 1, not
# undef), so emitBlockLast returned a null value and `do`/`require` saw a
# false return value ("... did not return a true value"). The wrappers are
# now inserted at the FRONT of the statement list, keeping the file's real
# last statement last.

my $pm = "/tmp/d318_smoke_$$.pm";
open my $fh, '>', $pm or die "open $pm: $!";
print {$fh} <<'PM';
package D318Smoke;
use POSIX qw(floor);
my $code = \&POSIX::floor;
1;
PM
close $fh;

my $r = do $pm;
print "result=", (defined $r ? $r : "UNDEF"), "\n";
print "err=[$@]\n" if $@;

unlink $pm;