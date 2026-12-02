# A named sub defined inside a block sees that block's lexicals (D296):
# the "static variable" idiom.
use strict;
use warnings;
{
    my $count = 0;
    sub next_id { return ++$count }
}
{
    my %cache;
    sub cached { my $k = shift; $cache{$k} //= "value $k"; return scalar keys %cache }
}
print "ids: ", join(",", next_id(), next_id(), next_id()), "\n";
print "cache sizes: ", cached("a"), cached("b"), cached("a"), "\n";
