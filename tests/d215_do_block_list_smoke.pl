# D215: the value of a `do { BLOCK }` in list context.
#
# `do { }` is an expression whose value is the block's last value,
# evaluated in the CALLER's context (like a sub body). In list context
# a list-producing last statement yields the whole list (not just its
# last element); in scalar context it yields the last element. Before
# the fix, `do { 1, 2, 3 }` always collapsed to its last element `3`
# regardless of context.

sub show {
    my ($n, $v) = @_;
    if (!defined $v) { print "$n UNDEF\n"; return; }
    print "$n [$v]\n";
}

sub showlist {
    my ($n, @vals) = @_;
    print "$n @vals\n";
}

# list context via array assignment — the whole list
my @a = do { 1, 2, 3 };
showlist("assign3", @a);

# scalar context via scalar assignment — last element only
my $x = do { 1, 2, 3 };
show("scalar3", $x);

# single-element list: list vs scalar
my @one = do { 42 };
showlist("one_list", @one);
show("one_scalar", do { 42 });

# void context: the value is discarded (no output)
do { 9, 9, 9 };
print "void-done\n";

# list context via push — the whole list is appended
my @b;
push @b, do { 10, 20, 30 };
showlist("push", @b);

# multi-statement block: last value is the list-producing expr
my @c = do { my $t = 10; $t, $t + 1, $t + 2 };
showlist("multistmt", @c);

# two do blocks joined in a list
my @d = (do { 1, 2 }, do { 3, 4 });
showlist("joined", @d);

# return of a list-producing do in list context
sub g { return do { 100, 200, 300 }; }
my @e = g();
showlist("retlist", @e);

# return of a do in scalar context
my $f = g();
show("retscalar", $f);

# do whose last statement is a scalar variable in list context
my @h = do { my $z = 7; $z };
showlist("scalarvar", @h);

# do returning undef
my @i = do { undef };
show("listundef", @i);

# comma operator with side effects runs each element (post-increment: the
# per-element values are the pre-increment states, matching perl)
my $cnt = 0;
my @j = do { $cnt++, $cnt++, $cnt++ };
showlist("sideeffect", @j);
show("count", $cnt);

# nested do in list context (trailing do as a comma element — the parser-accepted shape)
my @k = do { 5, do { 6, 7 } };
showlist("nested", @k);

# do whose body is a bare list-expression assignment
my @l = do { my @tmp = (8, 9); @tmp };
showlist("bodyassign", @l);
