# D327 deep: the EventEmitter shape — a hash of arrays keyed by event
# name, pushed through a method; existing vs fresh chains; several
# independent keys; and the chain rooted in a blessed object.
use strict; use warnings;

package D327EE;
sub new { my $c = shift; return bless { events => {} }, $c }
sub on {
    my ($self, $name, $cb) = @_;
    push @{ $self->{events}{$name} }, $cb;
    return $self;
}
sub count {
    my ($self, $name) = @_;
    return scalar @{ $self->{events}{$name} // [] };
}
package main;

my $ee = D327EE->new;
$ee->on(click => "handler1");
$ee->on(click => "handler2");
$ee->on(keyup => "handler3");
print "1 click-count=", $ee->count("click"), "\n";
print "2 keyup-count=", $ee->count("keyup"), "\n";
print "3 missing-count=", $ee->count("nope"), "\n";
print "4 click=[", join(",", @{ $ee->{events}{click} }), "]\n";

# unshift prepends into an existing chain
unshift @{ $ee->{events}{click} }, "first";
print "5 prepended=[", join(",", @{ $ee->{events}{click} }), "]\n";

# a chain rooted in a blessed object's nested hash
package D327Obj;
sub new { my $c = shift; return bless { pools => {} }, $c }
sub add {
    my ($self, $pool, $item) = @_;
    push @{ $self->{pools}{$pool} }, $item;
}
package main;
my $o = D327Obj->new;
$o->add("p1", "a");
$o->add("p1", "b");
$o->add("p2", "c");
print "6 p1=[", join(",", @{ $o->{pools}{p1} }), "]\n";
print "7 p2=[", join(",", @{ $o->{pools}{p2} }), "]\n";
print "8 p1-again=[", join(",", @{ $o->{pools}{p1} }), "]\n";