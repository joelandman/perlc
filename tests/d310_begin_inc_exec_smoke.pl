# D310: BEGIN { unshift @INC, DIR } is seen by the following `use`, and
# exec / system take a { PROGRAM } block before the argument list.
use strict; use warnings;
BEGIN
{
  unshift (@INC, 'tests/lib')
    unless $ENV{D310_NEVER_SET};
}
use D310::Front;
print D310::Front::who(), "\n";
my @cmd = ('echo', 'from', 'system');
my $r = system { $cmd[0] } @cmd;
print "r=$r\n";
