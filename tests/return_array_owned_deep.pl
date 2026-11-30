# A list result owns its array: named arrays, @_, @$ref, last-expression
# arrays, and map/grep/sort/reverse results, in scalar and list context.
my @g = (3, 1, 2);
my %h = (a => 1);
sub r_named  { return @g }
sub r_paren  { return (@g) }
sub r_map    { return map { $_ * 10 } @g }
sub r_grep   { return grep { $_ > 1 } @g }
sub r_sort   { return sort { $a <=> $b } @g }
sub r_rev    { return reverse @g }
sub r_deref  { my $r = \@g; return @$r }
sub r_args   { return @_ }
sub r_shift  { shift; return @_ }
sub last_arr { @g }
sub last_lex { my @l = (4, 5); @l }
sub ctx      { return wantarray ? "list" : "scalar" }

# each sub is called directly (\&$name symbolic code refs are a separate gap)
my %subs = (r_named => \&r_named, r_paren => \&r_paren, r_map => \&r_map,
            r_grep => \&r_grep, r_sort => \&r_sort, r_deref => \&r_deref,
            last_arr => \&last_arr, last_lex => \&last_lex);
for my $name (sort keys %subs) {
    my $code = $subs{$name};
    my @l = $code->();
    my $s = $code->();
    push @l, 99;
    print "$name: list=@l scalar=", (defined $s ? $s : "undef"), " g=@g\n";
}
my @rv = r_rev();
print "r_rev: list=@rv g=@g\n";
my @a = r_args(5, 6, 7);
my $n = r_args(5, 6, 7);
print "args: @a / $n\n";
my @b = r_shift("x", 8, 9);
print "shift: @b\n";
package Obj;
sub new { bless {}, shift }
sub all { my $s = shift; return @_ }
package main;
my $o = Obj->new;
my @m = $o->all(1, 2, 3);
my $ms = $o->all(1, 2, 3);
print "method: @m / $ms\n";
my @g2 = (r_named(), r_named());
print "twice: @g2 g=@g\n";
my $cnt = r_named();
my %c = (%h, extra => $cnt);
print "hash: ", join(",", map { "$_=$c{$_}" } sort keys %c), "\n";
print "ctx: ", ctx(), " ", scalar(ctx()), "\n";
print "deep_done\n";
