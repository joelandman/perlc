my @x;
for my $pair (["a",1],["b",2]) { push @x, sprintf("%s=%d", $pair->[0], $pair->[1]), }
print "A=[@x]\n";
my @u;
while (@u < 3) { unshift @u, @u + 1, }
print "B=[@u]\n";
sub sg { my @t; for (1) { push @t, "s(", 1 + 2, ",", 3, } push @t, join("-","x","y"); print "<", (join "|", @t), ">\n" }
sg();
push(@x, "paren");
print "C=", scalar(@x), "\n";
my @hs;
for (1) { push @hs, { k => 5 }, }
print "D=", $hs[0]{k}, " ", scalar(@hs), "\n";
my (@m, @n);
if (1) { push @m, 1, } elsif (0) { push @m, 2, }
do { push @n, 9, } until (1);
{ push @m, 4, }
print "E=[@m][@n]\n";
sub g2 { push @n, 8, }
g2();
print "F=[@n]\n";
print "done\n";
