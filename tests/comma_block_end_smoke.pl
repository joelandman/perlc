my @x;
for (1..2) { push @x, $_, }
print "n=", scalar(@x), " v=[@x]\n";
my @z;
sub g { push @z, 9, }
g();
print "z=[@z]\n";
print "done\n";
