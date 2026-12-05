# Long dynamic patterns through every regex entry point that uses the
# compiled-pattern cache: match, s///, s///e, split, and many distinct
# patterns (eviction).
use strict;
use warnings;
my $base = join "", map { chr(97 + $_ % 26) } 0 .. 199;
for my $len (125 .. 130, 254 .. 258) {
    my $p = substr($base, 0, $len);
    my $hit  = (substr($base, 0, $len) . "!") =~ /^\Q$p\E!/ ? 1 : 0;
    my $miss = (substr($base, 0, $len - 1) . "!") =~ /^\Q$p\E/ ? 1 : 0;
    print "len $len: hit=$hit miss=$miss\n";
}
my $common = "x" x 200;
my @pats = map { $common . $_ } qw(A B C D);
for my $t (@pats) {
    my @m = grep { $t =~ /^$_$/ } @pats;
    print "only self: ", (@m == 1 && $m[0] eq $t ? "yes" : "no"), "\n";
}
my $str = $common . "B" . "-" . $common . "C";
(my $r1 = $str) =~ s/$pats[1]/[b]/;
(my $r2 = $str) =~ s/$pats[2]/[c]/;
print "subst: ", length($r1), " ", substr($r1, 0, 3), " ", substr($r2, -3), "\n";
(my $r3 = $str) =~ s/($pats[2])/length($1)/e;
print "subst e: ", substr($r3, -3), "\n";
my @parts = split /$pats[1]/, "q${common}Bz${common}Cw";
print "split: ", scalar(@parts), " $parts[0] ", substr($parts[1], 0, 1), "\n";
my $n = 0;
for my $i (1 .. 600) {
    my $p = ("k" x 150) . $i;
    $n++ if (("k" x 150) . $i) =~ /^$p$/;
}
print "eviction: $n\n";
