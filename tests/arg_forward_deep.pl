# D299: @_ forwarding chains, methods, code refs, argument slices and
# hashes, map/grep over slices; vivification as perl.
sub show { join ",", map { defined $_ ? $_ : "u" } @_ }

# forwarding chains
sub w0 { $_[0] = "w0:" . $_[0] }
sub f1 { w0(@_) }
sub f2 { f1(@_) }
sub f3 { my @save = @_; f2(@_); }           # copies don't break the forward
sub f4 { &f2; }
sub f5 { goto &f4 }
sub f6 { my $cb = \&w0; $cb->(@_) }
sub f7 { w0(@_[1, 0]) }                      # a slice of @_
sub f8 { for my $v (@_) { w0($v) } }         # loop alias, then forward
for my $f (\&f1, \&f2, \&f3, \&f4, \&f5, \&f6, \&f7, \&f8) {
    my ($p, $q) = ("p", "q");
    $f->($p, $q);
    print "1: $p $q\n";
}
# a forwarder that never reaches a writer keeps copies semantics
sub reader { my $n = scalar(@_); return $n }
sub fr { reader(@_) }
my $keep = "k"; my $cnt = fr($keep, 2); print "1: $keep $cnt\n";

# &NAME; passes the current @_ (and sees shifts made before it)
sub count_args { scalar(@_) . ":" . join("", @_) }
sub amp_outer { shift; return &count_args; }
print "2: ", amp_outer(1, 2, 3), " ", amp_outer(), "\n";
sub amp_paren { return &count_args(); }
print "2: ", amp_paren(1, 2), "\n";

# methods forward @_
package Counter;
sub new { bless { n => 0 }, shift }
sub incr_arg { $_[1]++ }
sub forward { my $self = shift; $self->incr_arg(@_) }
sub forward2 { $_[0]->forward(@_[1 .. $#_]) }
package main;
my $c = Counter->new;
my $v = 5; $c->forward($v); $c->forward2($v);
print "3: $v\n";

# hashes: values alias, keys are copies
my %h = (a => 1, b => 2);
sub dbl_vals { for (my $i = 1; $i < @_; $i += 2) { $_[$i] *= 2 } }
sub fwd_h { dbl_vals(@_) }
dbl_vals(%h); fwd_h(%h);
sub up_keys { $_[0] = uc $_[0] if @_ }
up_keys(%h);
print "4: ", join(" ", map { "$_=$h{$_}" } sort keys %h), "\n";

# argument slices: aliased when written, created as in perl either way
my @a = (1, 2);
sub noop {}
noop(@a[3]); print "5: len=", scalar(@a), "\n";
sub set0 { $_[0] = "z" }
set0(@a[5]); print "5: len=", scalar(@a), " a5=$a[5]\n";
my %s; noop(@s{qw(x y)}); set0(@s{qw(w)});
print "5: ", join(",", map { "$_=" . ($s{$_} // "u") } sort keys %s), "\n";
my $ar = [10, 20, 30]; set0(@{$ar}[2]); set0(@$ar[1]); print "5: @$ar\n";
my $hr = { m => 1 }; set0(@{$hr}{qw(m)}); print "5: $hr->{m}\n";

# map / grep over slices alias $_
my @m = (1 .. 6);
my @r = map { $_ *= 2; $_ + 1 } @m[0, 2, 4];
print "6: @m | @r\n";
my $n = grep { $_ = -$_; 1 } @m[1, 3];
print "6: @m | n=$n\n";
my %mh = (x => 1, y => 2);
my @kv = grep { $_ += 100 } @mh{qw(x y z)};
print "6: ", join(",", map { "$_=" . ($mh{$_} // "u") } sort keys %mh), " | @kv\n";
my $mr = [1, 2, 3]; map { $_ .= "!" } @{$mr}[0, 2]; print "6: @$mr\n";
my @viv = (1); my @out = map { defined $_ ? $_ : "u" } @viv[0, 3]; print "6: len=", scalar(@viv), " @out\n";
# a temporary list stays a copy
my @t = map { $_ * 2 } @{[ 1, 2, 3 ]}[0, 1]; print "6: @t\n";

# a negative slice index before the start dies with the line
my @short = (1);
eval { for (@short[-4]) { } }; (my $e1 = $@) =~ s/ at \S+ line/ at line/; print "7: $e1";
eval { set0(@short[-3]) };     (my $e2 = $@) =~ s/ at \S+ line/ at line/; print "7: $e2";
