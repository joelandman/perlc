# Context fixes: sub lookup by name (\&$name, &$name, &{$name}), scalar()
# around calls inside lists, and scalar-context reverse returns.
package P;
sub hi { return "hi $_[0]" }
sub ctx { return wantarray ? "L" : "S" }
package main;
sub add { return $_[0] + $_[1] }
sub lst { return (4, 5, 6) }
sub ctx { return wantarray ? "L" : "S" }

for my $name (qw(add P::hi)) {
    my $ref = \&$name;
    print "$name: ", ref($ref), " ", $ref->(2, 3), " ", &$name(7, 1), " ", &{$name}(1, 1), "\n";
}
my $ln = "lst";
my @a = &$ln();
my $as = &$ln();
my @b = (\&$ln)->();
print "lst: @a / $as / @b\n";
my %dispatch = (plus => "add");
print "dispatch: ", &{ $dispatch{plus} }(10, 5), "\n";

my @ctx = (ctx(), scalar(ctx()), scalar ctx(), scalar(P::ctx()));
print "ctx: @ctx\n";
package O;
sub new { bless {}, shift }
sub mc { return wantarray ? "L" : "S" }
package main;
my $o = O->new;
my $cr = sub { return wantarray ? "L" : "S" };
my @oc = (scalar($o->mc), $o->mc, scalar($cr->()), $cr->());
print "objctx: @oc\n";
my @g = (3, 1, 2);
sub cnt { return @g }
my %h = (count => scalar(cnt()), list => [cnt()]);
print "hash: count=$h{count} list=@{$h{list}}\n";
sub two { return (5, 6) }
my $n = scalar(my @t = two());
print "assign_count: $n\n";

my @w = ("ab", "cd", "e");
sub rv1 { return reverse @w }
sub rv2 { reverse @w }
sub rv3 { return scalar reverse "xyz" }
sub rv4 { return reverse("ab", "cd") }
my $r1 = rv1(); my @r1 = rv1();
my $r2 = rv2();
my $r3 = rv3(); my @r3 = rv3();
my $r4 = rv4();
print "reverse: $r1 | @r1 | $r2 | $r3 @r3 | $r4\n";
print "deep_done\n";
