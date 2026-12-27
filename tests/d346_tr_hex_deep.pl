# D346 deep: tr/// \xHH / \xH escape expansion across delete and
# substitution forms, one- and two-digit hex, and \xHH mixed with literal
# characters in the same list.  Each line is checked against real perl.
use strict;
use warnings;

# 1. \xHH in a delete search list (CR = \x0d)
my $s1 = "a\x0db\x0dc"; my $n1 = ($s1 =~ tr/\x0d//);
print "1 n=$n1 s1=[$s1]\n";

# 2. \xH single hex digit: \xa == \x0a == LF, so it deletes the LF below
my $s2 = "a\x0ab"; my $n2 = ($s2 =~ tr/\xa//);
print "2 n=$n2 s2=[$s2]\n";

# 3. \xHH substitution (three bytes -> A B C).  Uses \x41\x42\x43 (A,B,C)
#    rather than low control bytes: a literal 0x02 byte in a string collides
#    with perlc's internal D51 \$/\@ escape marker, a separate known defect.
my $s3 = "\x41\x42\x43"; my $n3 = ($s3 =~ tr/\x41\x42\x43/XYZ/);
print "3 n=$n3 s3=[$s3]\n";

# 4. \xHH in BOTH search and replace lists
my $s4 = "\x0d\x0a\x0d\x0a"; my $n4 = ($s4 =~ tr/\x0d\x0a/-+/);
print "4 n=$n4 s4=[$s4]\n";

# 5. \xHH mixed with literal chars in one search list
my $s5 = "a\x0dbXc"; my $n5 = ($s5 =~ tr/\x0dX//);
print "5 n=$n5 s5=[$s5]\n";

# 6. \x0d\x0a pair (the Mojo header-strip shape), repeated
my $s6 = "h\x0de\x0dl\x0dl\x0do"; my $n6 = ($s6 =~ tr/\x0d\x0a//);
print "6 n=$n6 s6=[$s6]\n";

# 7. no match: count 0, string untouched
my $s7 = "clean"; my $n7 = ($s7 =~ tr/\x0d\x0a//);
print "7 n=$n7 s7=[$s7]\n";

# 8. \x09 (tab) and \x0b/\x0c distinct from \x0a
my $s8 = "a\x09b\x0bc\x0cd"; my $n8 = ($s8 =~ tr/\x09\x0b\x0c//);
print "8 n=$n8 s8=[$s8]\n";