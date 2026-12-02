# $| through every write form: $|++, reading it back, local $| restoring the
# old setting, print STDOUT, say, and the select((select($fh), $| = 1)[0])
# idiom, where $| belongs to whichever handle is selected.
use strict;
use warnings;
use feature 'say';
print "start: [$|]\n";
$|++;
print "after ++: [$|]\n";
print STDERR "err after ++\n";
print STDOUT "explicit STDOUT\n";
say "said";
print STDERR "err after say\n";
{
    local $| = 0;
    print "inside local: [$|]\n";
}
print "after local: [$|]\n";
print STDERR "err after local\n";
my $old = select(STDERR);
print STDOUT "STDERR selected, \$| reads [$|]\n";
$| = 1;
select($old);
print "back on STDOUT: [$|]\n";
print STDERR "err final\n";
$| = 0;
print "off: [$|]\n";
$| = 5;
print "any true value reads back as [$|]\n";
print STDERR "err last\n";
