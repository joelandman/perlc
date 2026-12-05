# D299h: rand/srand, deeper: rand with 0 / negative / no argument, srand(0)
# ("0 but true"), seeds past 32 bits, List::Util shuffle/sample under srand,
# string ranges ("x".."ab", "Zx".."AAb", "b".."a", ""..""), the numeric
# rule ("1".."3", 1.5..3.7, undef.."c"), foreach over a string range, and
# the magic increment on "007", "Az", "zz9", "a-b", "9".
use strict;
use warnings;
no warnings 'uninitialized';
use List::Util qw(shuffle sample);
my $s7 = srand(7);
print "1: $s7 ", join(" ", map { sprintf "%.6f", $_ } rand(), rand, rand(0), rand(-10), rand(2.5)), "\n";
my $z = srand(0);
print "2: $z ", sprintf("%.6f", rand(10)), "\n";
srand(4294967297); print "3: ", sprintf("%.10f", rand()), "\n";
srand(3.9);        print "4: ", sprintf("%.10f", rand()), "\n";
for my $seed (1 .. 6) {
    srand($seed);
    print "5.$seed: ", join(",", shuffle(1 .. 8)), " | ", join(",", sample(3, "a" .. "j")), " | ",
          join(",", sample(9, 1 .. 4)), "\n";
}
srand(9);
print "6: ", join(" ", map { int(rand(6)) + 1 } 1 .. 20), "\n";
print "7: ", join(",", "x" .. "ab"), " | ", join(",", "Zx" .. "AAb"), " | ", join(",", "b" .. "a"), " | [",
      join(",", "" .. ""), "] | ", join(",", "a9" .. "b2"), " | ", scalar(my @all = ("a" .. "zz")), "\n";
print "8: ", join(",", "1" .. "3"), " ", join(",", "-2" .. "1"), " ", join(",", 1.5 .. 3.7), " ",
      join(",", "x" .. "x"), " ", scalar(my @u = (undef .. "c")), "\n";
my $out = "";
for ("a" .. "c") { $out .= "[$_]" }
for my $l ("A" .. "C") { $out .= $l }
print "9: $out\n";
my @inc = ("007", "Az", "zz9", "a-b", "9", "zZ99", "");
for (@inc) { my $c = $_; $c++; print "10: [$_] -> [$c]\n" }
