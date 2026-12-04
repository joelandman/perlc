# D299f: List::Util, deeper: scalar vs list context, empty lists, odd
# pair lists, negative head/tail counts, zip/mesh variants with uneven
# arrays, pair objects, uniq variants, blocks reading $a/$b and $_,
# qualified calls without an import, and pairwise from the same machinery.
use strict;
use warnings;
use List::Util qw(maxstr minstr sum0 product shuffle sample uniqnum uniqint
                  uniqstr pairs unpairs pairkeys pairvalues pairmap pairgrep
                  pairfirst head tail zip mesh zip_shortest mesh_longest
                  reductions notall);
print "1: ", (defined maxstr() ? "def" : "undef"), " ", maxstr("a"), " ", minstr("b", "a", "c"), "\n";
print "2: ", sum0(-1, 1), " ", product(1.5, 2), " ", product(-2, 3), " ", product(10 ** 10, 10 ** 10), "\n";
my @sh = shuffle(1 .. 10);
print "3: ", scalar(@sh), " ", join(",", sort { $a <=> $b } @sh), " ", scalar(my @s2 = sample(3, 1 .. 10)), "\n";
print "4: ", join(",", uniqnum(0, -0.0, "0", 1.5, "1.50", 10, "1e1")), " | ",
             join(",", uniqint(1.1, 1.9, 2, -1.5, -1)), " | ",
             join(",", uniqstr("a", "b", "a", "")), " | ", scalar(uniqnum(1, 1, 2)), "\n";
my @p = pairs(one => 1, two => 2, three => 3);
print "5: ", scalar(@p), " ", ref($p[0]), " ", join(",", map { $_->[0] . "-" . $_->[1] } @p), "\n";
my $pk = join(",", map { defined $_ ? $_ : "u" } pairkeys(a => 1, "b"));
my $pv = join(",", map { defined $_ ? $_ : "u" } pairvalues(a => 1, "b"));
my @odd = pairs(1, 2, 3);
print "6: $pk $pv ", scalar(@odd), "\n";
print "7: ", join(",", map { defined $_ ? $_ : "u" } unpairs([k => "v"], ["solo"])), "\n";
my %h = (apple => 3, pear => 0, plum => 7);
my @big = pairgrep { $b > 1 } map { $_ => $h{$_} } sort keys %h;
my $cnt = pairgrep { $b > 1 } map { $_ => $h{$_} } sort keys %h;
print "8: @big | $cnt\n";
print "9: ", join(",", pairfirst { $a =~ /^p/ } map { $_ => $h{$_} } sort keys %h), " | ",
             scalar(pairfirst { $b > 100 } (a => 1)) ? "found" : "none", "\n";
print "10: ", join(",", pairmap { ($a, $b * 2) } (x => 1, y => 2)), " | ",
              join(",", pairmap { uc $a } (k => 1, l => 2)), "\n";
print "11: ", join(",", head(-2, 1 .. 5)), " ", join(",", tail(-2, 1 .. 5)), " ",
              join(",", head(10, 1, 2)), " ", scalar(head(2, 7, 8, 9)), "\n";
my @za = (1, 2, 3);
my @zb = ("a");
print "12: ", join(";", map { join ",", map { defined $_ ? $_ : "u" } @$_ } zip(\@za, \@zb)), " | ",
              join(";", map { "@$_" } zip_shortest(\@za, \@zb)), " | ",
              join(",", map { defined $_ ? $_ : "u" } mesh_longest(\@za, \@zb)), "\n";
print "13: ", join(",", reductions { $a . $b } qw(a b c)), " | ", scalar(reductions { $a + $b } 1, 2, 3), " | ",
              join(",", reductions { $a + $b } 5), "\n";
print "14: ", ((notall { length } "a", "b") ? "y" : "n"), ((notall { $_ } ()) ? "y" : "n"), "\n";
print "15: ", List::Util::maxstr("q", "r"), " ", List::Util::sum0(), " ", join(",", List::Util::head(1, 4, 5)), "\n";
our ($a, $b);
my @pm = pairmap { "$a$b" } (1, 2, 3, 4);
my @sorted = sort { $b <=> $a } (1, 3, 2);
print "16: @pm | @sorted\n";
