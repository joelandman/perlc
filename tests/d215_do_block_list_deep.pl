# D215 deep: the value of a `do { BLOCK }` in list position.
#
# `do { }` is an expression whose value is the block's last value,
# evaluated in the CALLER's context (like a sub body). In list context a
# list-producing last statement yields the WHOLE list, not just its last
# element; in scalar context it yields the last element. Before the fix
# `do { 1, 2, 3 }` always collapsed to its last element `3` regardless of
# context. This deep test stresses: do-blocks in list position inside
# other list-building forms, as sub-call/print/push/unshift arguments,
# carrying side effects, with if/else/elsif arms that are themselves
# list-producing, and nested do blocks.

sub show {
    my ($n, $v) = @_;
    if (!defined $v) { print "$n UNDEF\n"; return; }
    print "$n [$v]\n";
}

sub showlist {
    my ($n, @vals) = @_;
    print "$n @vals\n";
}

# side effects run once per element, in order, producing the spread
# (non-mutating list values so perlc and perl agree: the in-place
# pre-increment form is a known perl internals quirk, out of scope here)
showlist("seq", do { 1, 2, 3 });
showlist("seq2", do { "a", "b" });

# do-block whose last statement is an if/else that yields a list in each
# arm — the taken arm's whole list comes back in list context, its last
# element in scalar context.
showlist("iflist",  do { if (1) { (10, 20, 30) } else { (40, 50) } });
show("ifscalar",    do { if (1) { (10, 20, 30) } else { (40, 50) } });
showlist("iflist0", do { if (0) { (10, 20, 30) } else { (40, 50) } });
show("ifscalar0",   do { if (0) { (10, 20, 30) } else { (40, 50) } });
showlist("elsif",   do { if (0) { 1 } elsif (0) { 2 } elsif (1) { (7, 8) } });

# do-block as a print argument — expands to its whole list (print's
# argument is in list context)
print "print: ";
print do { 1, 2, 3 };
print "\n";

# do-blocks as elements of an explicit list literal — each expands in list
# position; a bare scalar element keeps its own value
showlist("aslist-args", (do { 1, 2 }, 5, do { 6 }));

# do-blocks as the arguments of an explicit parenthesized list
showlist("nested-in-arr", (do { 1, 2 }, do { 3, 4 }, do { 5 }));

# nested do: the inner do's whole list comes back through the outer block
showlist("nested", do { my @inner = (1, 2, 3); @inner });

# do-block returning a list from inside a named sub, used in list context
sub gen { return (1000, 2000, 3000); }
my @subbed = do { gen() };
showlist("subgen", @subbed);
my $sublast = do { gen() };
show("subgen-scalar", $sublast);

# do-block whose body ends in a list-producing grep, in list context
my @grepd = do { grep { $_ > 1 } (1, 2, 3, 4) };
showlist("grep-in-do", @grepd);
show("grep-in-do-scalar", do { grep { $_ > 1 } (1, 2, 3, 4) });

# scalar do of a grep returns count (scalar) — matches perl
show("scalar-of-grep", scalar do { grep { $_ > 1 } (1, 2, 3, 4) });

# void do-block with a list-producing body — value discarded, side effect runs
my $vc = 0;
do { ++$vc, ++$vc };
show("void-ran", $vc);

# unshift do-block list to the front
my @u = (9, 9);
unshift @u, do { 1, 2, 3 };
showlist("unshift", @u);

# do-block producing an empty list (last stmt is empty list) — yields nothing
my @empty = do { () };
show("empty-len", @empty);

# do-block in a ternary that itself yields a list element-wise
my @tern = do { 1 > 0 ? (1, 2) : (3, 4) };
showlist("tern-do", @tern);
