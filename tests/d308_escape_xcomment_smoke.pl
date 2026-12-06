# D308: "\(" is "(" in a double-quoted string, and variables named in a
# /x pattern's # comments are not interpolated.
use strict; use warnings;
my $item = "\\\(bu";
print "$item\n";
print "a\.b\/c\(d\)\#\!\n";
my $u;
print "match\n" if "abc" =~ m/
    b    # $u is only a comment, so is $1
/x;
