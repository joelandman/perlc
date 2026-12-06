# D310 deep: unshift and push forms with and without parens, several
# directories; system { PROG } with a different argv[0],
# and exec { PROG } LIST at the end.
use strict; use warnings;
BEGIN { push @INC, 'tests/lib/no-such-dir', 'tests/lib/also-missing' }
BEGIN { unshift @INC, "tests/lib" }
use D310::Front;
use D310::Back;
print D310::Front::who(), " ", D310::Back::who(), "\n";
$| = 1;
my @p = ('echo', 'one', 'two');
my $r = system { $p[0] } @p;
print "r=$r ?=$?\n";
system { 'sh' } 'argv0name', '-c', 'echo $0 ran';
system({ 'sh' } 'paren', '-c', 'echo $0 ran');
my $prog = 'printf';
exec { $prog } 'printf', "%s|%s\n", 'exec', 'done' or print "exec failed\n";
