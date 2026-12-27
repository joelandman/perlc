# D342: a native qualified call flattens array/list arguments into the
# callee's @_ — `Mojo::Util::camelize(@args)` passes the LIST, not the
# array as one scalar. Controller::stash is `Mojo::Util::_stash(stash =>
# @_)`, and pushing @_ as one scalar made _stash see an integer invocant
# and return undef (every render fell through to "Nothing has been
# rendered"). emitArrayPtr yields the container for list-shaped args;
# extendFromList spreads it.
use strict; use warnings;
use Mojo::Util;

my @args = ("hello_world_foo");
print "1 flat=[", Mojo::Util::camelize(@args), "]\n";

# through a sub: @_ forwarded to the native call
sub callthru { my @a = @_; return Mojo::Util::camelize(@a) }
print "2 thru=[", callthru("foo_bar_baz"), "]\n";

# a slice argument
my @two = ("a_b", "c_d");
print "3 slice=[", join(",", map { Mojo::Util::camelize($_) } @two), "]\n";

# the @_ delegation shape (Controller::stash is `Mojo::Util::_stash(stash
# => @_)`): the list must arrive as the call's arguments
sub fwd { return Mojo::Util::camelize(@_) }
print "4 at-shape=[", fwd("delegation_test"), "]\n";

# scalar args still pass as scalars (no accidental flattening of a ref)
my $s = "single_value";
print "5 scalar=[", Mojo::Util::camelize($s), "]\n";
my $aref = ["not_a_list"];
print "6 ref=[", ref($aref), "]\n";

# multiple list args: the first reaches the native (camelize takes $_[0])
sub twoargs { return Mojo::Util::camelize(@_) }
print "7 twoargs=[", twoargs("one_two", "three_four"), "]\n";