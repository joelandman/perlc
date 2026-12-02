# @_ aliasing (D292): returning $_[0], returning @_, shift then write,
# foreach over @_, list-assignment swap, s/// and chomp on $_[0], an
# aliasing sub passing $_[0] on to another, methods and code refs, a die
# inside an aliasing sub, a loop counter, recursion, and @_ = () (which
# drops the aliases without touching the caller).
use strict;
use warnings;

sub first_back { $_[0] .= "!"; return $_[0] }
my $s = "hi";
my $got = first_back($s);
$got .= "?";
print "returned copy: $got, original: $s\n";

sub all_back { $_[0] = uc $_[0]; return @_ }
my ($p, $q) = ("a", "b");
my @back = all_back($p, $q);
$back[1] = "changed";
print "list return: @back / $p $q\n";

sub after_shift { my $first = shift; $_[0] *= 10; $first }
my ($m, $n) = (3, 4);
my $f = after_shift($m, $n);
print "after shift: f=$f m=$m n=$n\n";

sub double_all { $_ *= 2 for @_ }
my @nums = (1, 2, 3);
my $lone = 5;
double_all(@nums, $lone);
print "foreach over \@_: @nums $lone\n";

sub swap { @_[0, 1] = @_[1, 0] if 0; ($_[0], $_[1]) = ($_[1], $_[0]) }
my ($left, $right) = ("L", "R");
swap($left, $right);
print "swap: $left $right\n";

sub clean { $_[0] =~ s/\s+$//; chomp $_[1] }
my ($txt, $line) = ("text   ", "line\n");
clean($txt, $line);
print "subst+chomp: [$txt] [$line]\n";

sub outer_inc { inner_inc($_[0]); $_[0] += 100 }
sub inner_inc { $_[0]++ }
my $chain = 1;
outer_inc($chain);
print "chain: $chain\n";

package Counter;
sub new { bless { n => 0 }, shift }
sub bump { my $self = shift; $self->{n}++; $_[0] = "bumped $self->{n}" }
package main;
my $c = Counter->new;
my $note = "none";
$c->bump($note);
print "method: $note\n";

my $code = sub { $_[0] = "via code ref" };
my $target = "before";
$code->($target);
print "code ref: $target\n";

sub boom { $_[0] = "partial"; die "boom\n" }
my $before = "intact";
eval { boom($before) };
print "die in aliasing sub: $before, error: $@";

sub add_to { $_[0] += $_[1] }
my $total = 0;
for my $i (1 .. 10) { add_to($total, $i) }
print "loop total: $total\n";

sub countdown { return if $_[0] <= 0; $_[0]--; countdown($_[0]) }
my $cd = 5;
countdown($cd);
print "recursion: $cd\n";

sub reset_args { @_ = (); return scalar @_ }
my $keep = "kept";
my $cnt = reset_args($keep);
print "after \@_ = (): $keep, count $cnt\n";

my %cfg;
sub set_default { $_[0] //= "default" }
set_default($cfg{mode});
set_default($cfg{mode});
my @list;
set_default($list[2]);
print "deferred: $cfg{mode}, list len ", scalar(@list), " [", join(",", map { $_ // "u" } @list), "]\n";
