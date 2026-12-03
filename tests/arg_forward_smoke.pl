# @_ aliasing through forwarding (D299): a sub that hands its @_ to a sub
# that writes it (`inner(@_)`, `&inner;`, `goto &inner`) passes the
# caller's variables; `f(%h)` aliases the values, `f(@a[0,1])` the slice
# elements, and map/grep over a slice alias $_.
sub inner { $_[0] = "set"; $_[1] .= "+" }
sub via_call { inner(@_) }
sub via_amp  { &inner; }
sub via_goto { goto &inner }
for my $f (\&via_call, \&via_amp, \&via_goto) {
    my ($x, $y) = ("x", "y");
    $f->($x, $y);
    print "$x $y\n";
}
my %h = (k => 1); sub setv { $_[1] = 10 } setv(%h); print "h=$h{k}\n";
my @a = (1, 2, 3); sub bump { $_++ for @_ } bump(@a[0, 2]); print "a=@a\n";
map { $_ *= 10 } @a[1, 2]; grep { $_-- } @a[0]; print "a=@a\n";
