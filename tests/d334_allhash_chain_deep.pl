# D334 deep: the Prefork manager shape — a pool hash keyed by pid built
# through a method-call chain, nested per-worker state, deletion and
# re-add, and the same chain read through a different method. Every level
# is a hash key, rooted in a call, never a bare scalar.
use strict; use warnings;

package D334Deep;
sub new    { my $c = shift; return bless { workers => {}, stats => {} }, $c }
sub w      { return $_[0]{workers} }
sub stat   { return $_[0]{stats} }
sub add    { my ($s, $pid) = @_; $s->w->{$pid} = { pid => $pid, started => 1, hits => 0 }; return $s->w->{$pid} }
package main;

my $m = D334Deep->new;

# add workers through the call chain
for my $pid (301, 302, 303) {
    $m->add($pid);
    $m->w->{$pid}{hits}++;
    $m->w->{$pid}{hits}++;
}
print "1 count=", scalar(keys %{ $m->w }), "\n";
print "2 hits-301=", $m->w->{301}{hits}, "\n";

# per-worker nested state through the chain
$m->w->{302}{last} = { time => 1, ok => 1 };
print "3 nested-302=", $m->w->{302}{last}{ok}, "\n";

# stats accumulated through a DIFFERENT call-rooted chain
$m->stat->{total} = 0;
$m->stat->{total} += $m->w->{$_}{hits} for keys %{ $m->w };
print "4 total=", $m->stat->{total}, "\n";

# delete one, the rest persist
delete $m->w->{302};
print "5 after-delete count=", scalar(keys %{ $m->w }), "\n";
print "6 301-still=", $m->w->{301}{pid}, "\n";

# re-add through the chain
$m->add(302);
print "7 re-add hits=", $m->w->{302}{hits}, "\n";
print "8 re-add count=", scalar(keys %{ $m->w }), "\n";

# the chain through stat() is independent of workers()
print "9 indep=", (exists $m->stat->{301} ? "shared" : "separate"), "\n";