# D299: scalar(EXPR) forms in list and scalar context, vs perl.
my %h = (a => 1, b => 2);
my @a = (5, 6, 7);
my $hr = \%h;
my $ar = \@a;
sub ctx { wantarray ? "list" : "scalar" }
my @list = (
    scalar(keys %h), scalar(values %h), scalar(keys %$hr), scalar(@a), scalar(@$ar),
    scalar(grep { $_ > 5 } @a), scalar(map { ($_, $_) } @a), scalar(reverse "abc"),
    scalar(reverse("ab", "cd")), scalar("str"), scalar(3 + 4), scalar(ctx()),
    scalar(my @t = (1, 2, 3)), scalar(@{[ 1, 2 ]}), scalar(($a[0])),
);
print join("|", @list), "\n";
sub r1 { return scalar(keys %h) }
sub r2 { return scalar(grep { 1 } @a) }
sub r3 { return scalar(reverse "xy") }
sub r4 { scalar(values %$hr) }
sub r5 { return (scalar(@a), scalar(keys %h)) }
my @r = (r1(), r2(), r3(), r4(), r5());
print "@r\n";
my %built = (n => scalar(keys %h), m => scalar(@a));
print join(",", map { "$_=$built{$_}" } sort keys %built), "\n";
my $lt = scalar(localtime(0)) =~ /1970|1969/ ? "epoch" : "other";
print "$lt\n";
my $s = scalar(@a) + scalar(keys %h);
print "$s\n";
