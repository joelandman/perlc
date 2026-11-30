# D215 (1c) deep: the value of a `do { BLOCK }` is the block's last value, and
# a trailing print / say / printf contributes its return value (1) — but only
# when it is the LAST statement of the block. Earlier print/say/printf are
# side effects; the value comes from the final statement. Covers scalar,
# list, void, embedded, and "last is not a print" cases.

use v5.10;

# trailing print -> 1
my $a = do { print "aa" };

# trailing say -> 1
my $b = do { say "bb" };

# trailing printf -> 1
my $c = do { printf "%d", 3 };

# void context: value discarded, only the side effect shows
do { print "void-print\n" };

# print is NOT the last statement -> block value is the last expression
my $d = do { print "ignored-side-effect\n"; 40 + 2 };

# two prints then a number -> the number wins, not the prints
my $e = do { print "x"; print "y"; 7 };

# a print followed by another print as last -> last print's return (1)
my $f = do { print "first\n"; print "second\n" };

# list context: each element is the do-block's value
my @g = (do { print "p1" }, do { say "p2" }, do { printf "%d", 9 });
print "list=", join(",", @g), "\n";

# embedded in arithmetic: the trailing printf's return (1)
my $h = 5 + do { printf "%d", 100 };

# a do-block whose LAST statement is a normal expression is unaffected
my $i = do { my $t = 6; $t * 7 };

# all three print-family verbs at once, last is printf
my $j = do { print "A"; say "B"; printf "%d", 5 };

print "a=[$a]\n";       # 1
print "b=[$b]\n";       # 1
print "c=[$c]\n";       # 1
print "d=[$d]\n";       # 42
print "e=[$e]\n";       # 7
print "f=[$f]\n";       # 1
print "h=[$h]\n";       # 6
print "i=[$i]\n";       # 42
print "j=[$j]\n";       # 1
