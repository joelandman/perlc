# D299 companions: compound assignment and increment shapes vs perl.
sub show { join ",", map { defined $_ ? $_ : "u" } @_ }

# 1. **= on every target shape
my $s = 3; $s **= 3;
my %h = (x => 2); $h{x} **= 10;
my @a = (5); $a[0] **= 2;
my $r = { k => 4 }; $r->{k} **= 0.5;
my $ar = [9]; $ar->[0] **= 2;
my $f = 2; $f **= -1;
print "1: $s $h{x} $a[0] $r->{k} $ar->[0] $f\n";

# 2. % and %= after a hash subscript, an arrow, a slice, a deref block
my %m = (a => 17, b => -7);
my $mr = \%m;
my @ma = (10, 11);
print "2: ", $m{a} % 5, " ", $mr->{a} % 4, " ", $m{b} % 3, " ", ${$mr}{a} % 6, " ", @{[ 9 ]}[0] % 4, "\n";
$m{a} %= 5; $mr->{b} %= 4; $ma[1] %= 3;
my %n = (k => 8); my $q = $n{k} % 3 + $n{k} * 2 % 5;
print "2: $m{a} $m{b} $ma[1] $q\n";
my %e; for my $k (1 .. 3) { $e{$k} = $k * 10 } my @mods = map { $e{$_} % 7 } sort keys %e;
print "2: @mods\n";
# a block before a hash still reads % as a sigil
my %blk; if (1) { %blk = (z => 1) } %blk = (%blk, y => 2);
print "2: ", join(",", map { "$_=$blk{$_}" } sort keys %blk), "\n";

# 3. post-increment of undef is 0, post-decrement of undef is undef
my ($p1, $p2, %ph, @pa);
my @v = ($p1++, $ph{x}++, $pa[2]++);
my @w = ($p2--, $ph{y}--, $pa[5]--);
my $hr = {}; my $o1 = $hr->{n}++; my $o2 = $hr->{m}--;
print "3: ", show(@v), " | ", show(@w), " | ", show($o1, $o2), " | $p1 $ph{x} $pa[2] $p2 $hr->{n} $hr->{m}\n";
my $str = "a9"; my $so = $str++; print "3: $so $str\n";

# 4. op= through a reference to a named array, every element kind
my @named = (1, 2.5, "7", "abc", undef);
my $nr = \@named;
$nr->[0] *= 3; $nr->[1] *= 2; $nr->[2] += 1.5; $nr->[3] .= "d"; $nr->[4] += 2;
$nr->[1] /= 2; $nr->[0] -= 0.5; $nr->[7] += 1;
$nr->[-1] *= 4;
print "4: ", show(@named), " n=", scalar(@named), "\n";
my $val = ($nr->[0] *= 2) + 1;
print "4: val=$val\n";
my @fl = (1.5, 2.5); my $flr = \@fl;
for (1 .. 3) { $flr->[0] *= 2; $flr->[1] += 0.25 }
print "4: @fl\n";
my $dz = eval { $flr->[0] /= 0; 1 } ? "no" : "died";
print "4: div zero $dz\n";

# 5. an element lvalue before the start of the array dies, with the line
my @short = (1, 2);
for my $code (sub { $short[-3]++ }, sub { $short[-5] .= "x" }, sub { my $x = \$short[-4] },
              sub { $short[-3] ||= 1 }, sub { for ($short[-9]) { } }) {
    eval { $code->() };
    (my $msg = $@) =~ s/ at .*//s;
    print "5: $msg\n";
}
print "5: @short\n";
