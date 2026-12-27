# D334: an all-hash-key chain rooted in ANY expression (a method call, a
# function call, a deref — not just a bare scalar) autovivifies like the
# scalar-rooted case. Found via Mojo::Server::Prefork's
# `$self->emit(spawn => $pid)->{pool}{$pid} = {...}`: the method-call base
# matched neither autoviv chain shape, so the write fell to the plain
# non-autovivifying deref fallback — the intermediate {pool} hash was never
# created, the pool stayed empty, and the manager respawned workers
# forever (12k+ "Worker N started" in ~11s).
use strict; use warnings;

package D334Mgr;
sub new   { my $c = shift; return bless { store => {} }, $c }
sub emit  { return $_[0]{store} }          # returns a hashref, like emit()
sub pool  { return $_[0]{store}{pool} }
package main;

# method-call base, two levels
my $m = D334Mgr->new;
$m->emit->{a}{b} = 1;
print "1 meth-chain=", $m->emit->{a}{b}, "\n";

# method-call base returning the SAME hash twice: the pool must persist
$m->emit->{pool}{101} = { pid => 101, healthy => 1 };
$m->emit->{pool}{102} = { pid => 102, healthy => 0 };
print "2 pool-101-pid=", $m->emit->{pool}{101}{pid}, "\n";
print "3 pool-102-healthy=", $m->emit->{pool}{102}{healthy}, "\n";
print "4 pool-count=", scalar(keys %{ $m->emit->{pool} }), "\n";

# the Prefork write shape exactly: ->{pool}{$pid} = {...} through a call
$m->pool->{203} = { pid => 203 };
print "5 via-pool=", $m->pool->{203}{pid}, "\n";

# function-call base (cached, so the write persists for the read-back)
my %cache;
sub gethash { return $cache{h} //= { x => {} } }
gethash()->{x}{y} = "deep";
print "6 fn-base=", gethash()->{x}{y}, "\n";

# deref base
my $href = { top => {} };
$href->{top}{mid}{low} = 42;
print "7 deref-base=", $href->{top}{mid}{low}, "\n";

# a mixed chain (hash then ARRAY index) still works through the call base
$m->emit->{list} = [];
push @{ $m->emit->{list} }, "one";
push @{ $m->emit->{list} }, "two";
print "8 mixed=[", join(",", @{ $m->emit->{list} }), "]\n";