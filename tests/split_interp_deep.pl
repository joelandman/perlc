# split with interpolated patterns: scalars, array and hash elements,
# alternations, flags, captures, LIMIT, scalar context, $_, map, and a
# pattern that changes between calls.
use strict;
use warnings;
my $ws = '\s+';
my %h = (d => '-');
my @list = ('\|', ',');
my $alt = 'a|b';
print join("/", split /$ws/, "one  two\tthree"), "\n";
print join("/", split /$h{d}/, "2026-12-05"), "\n";
print join("/", split /$list[0]/, "p|q|r"), "\n";
print join("/", split /$alt/, "xaybz"), "\n";
print join("/", split /${alt}c/, "1ac2bc3"), "\n";
my $X = 'x';
print join("/", split /$X/i, "aXbxc"), "\n";
print join("/", split /($list[1])/, "1,2,3"), "\n";
print join("/", split /$list[1]/, "1,2,3,4", 2), "\n";
print join("/", split /$list[1]/, "1,2,,,"), "|\n";
print join("/", split /$list[1]/, "1,2,,,", -1), "|\n";
my $n = () = split /$list[1]/, "a,b,c,d";
print "count: $n\n";
my $cnt = split /$list[1]/, "a,b,c";
print "scalar: $cnt\n";
for my $p (',', ';', 'z') {
    my @f = split /$p/, "a,b;c";
    print "$p => ", scalar(@f), "\n";
}
$_ = "k=v=w";
my $eq = '=';
my @kv = split /$eq/;
print "dollar_: @kv\n";
my @rows = map { [split /$list[1]/] } ("1,2", "3,4,5");
print "map: ", join(" ", map { scalar(@$_) } @rows), "\n";
my $dot = '.';
print "meta: ", scalar(my @m = split /\Q$dot\E/, "a.b.c"), "\n";
print "anchor: ", join("/", split /^$X/m, "xa\nxb"), "\n";
my $empty = '';
print "empty: ", join("/", split /$empty/, "abc"), "\n";

# @_ outside a sub
sub args { scalar(@_) . ":" . join(",", @_) }
print "file \@_: ", args(@_), " ", &args, " ", scalar(@_), "\n";
my @copy = @_;
print "copy: ", scalar(@copy), "\n";
push @_, 7, 8;
print "after push: ", args(@_), " ", &args, "\n";
sub inner { &args }
print "in sub: ", inner(1, 2, 3), "\n";

# list assignment of split: perl's implicit LIMIT is the number of
# scalars + 1, so empty fields survive; `undef` keeps its position
my ($s1, $s2, $s3) = split /,/, "x,,";
print "implicit: ", join("|", map { defined $_ ? "'$_'" : "undef" } $s1, $s2, $s3), "\n";
my ($m1, undef, $m3) = split /,/, "p,q,r,";
print "undef slot: $m1 $m3\n";
my ($d1, $d2, $d3) = (1, 2, 3);
my ($e1, undef, $e3) = ($d1, $d2, $d3);
print "plain undef slot: $e1 $e3\n";
my ($head, @tail) = split /,/, "h,t1,,";
print "with array: $head ", scalar(@tail), "\n";
my ($o1, $o2);
($o1, $o2) = split /$list[1]/, "u,,";
print "assign: ", defined $o2 ? "'$o2'" : "undef", "\n";
if ((my ($w1, $w2) = split /,/, "m,,")) { print "cond: ", defined $w2 ? "'$w2'" : "undef", "\n" }
for my $line ("a,1,x", "b,2,y") {
    if (my ($k, undef, $v) = split /,/, $line) { print "loop: $k $v\n" }
}
