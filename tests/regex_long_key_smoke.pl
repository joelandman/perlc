# The regex cache keyed patterns by their first 127 bytes: two longer
# patterns with a common prefix shared one compiled regex, and a 127-byte
# pattern wrote one byte past the key buffer.
my $prefix = "a" x 130;
my $p1 = $prefix . "X";
my $p2 = $prefix . "Y";
my $s  = $prefix . "Y";
print "p1: ", ($s =~ /$p1/ ? "match" : "no"), "\n";
print "p2: ", ($s =~ /$p2/ ? "match" : "no"), "\n";
my $p127 = "b" x 127;
print "127: ", (("b" x 127) =~ /^$p127$/ ? "match" : "no"), "\n";
