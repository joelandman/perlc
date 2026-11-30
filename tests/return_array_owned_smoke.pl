# `return @arr` must hand back a copy: the caller's use must not touch @arr.
my @g = (1, 2, 3);
sub f { return @g }
my $x = f();
my @y = f();
push @y, 9;
print "x=$x g=@g y=@y\n";
sub k { return @_ }
my @w = k(7, 8);
print "w=@w\n";
