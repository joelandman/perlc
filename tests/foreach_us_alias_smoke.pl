# D299f: foreach and map/grep alias the global $_, so a sub called from
# the loop body reads (and writes) the current element.
use strict;
use warnings;
sub show { print "[$_]" }
for (1, 2, 3) { show() }
print "\n";
my @w = ("  a ", " b", "c  ");
sub trim { s/^\s+//; s/\s+$// }
trim() for @w;
print join("|", @w), "\n";
my @m = map { show(); $_ * 2 } 4, 5;
print "\n@m\n";
my @g = grep { show(); $_ % 2 } 6, 7;
print "\n@g\n";
open my $fh, "<", $0 or die;
my $n = 0;
$n++ while <$fh>;
close $fh;
print $n > 10 ? "lines ok\n" : "lines $n\n";
