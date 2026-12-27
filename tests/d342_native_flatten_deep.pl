# D342 deep: flattening through more call shapes — a hash element as the
# argument, a nested native call whose argument is itself a flattened
# list, the exact Controller::stash delegation shape through a method, an
# inline list, and a ref that must NOT flatten. (The empty-array native
# case is omitted: camelize() on no args makes real perl warn "uninit",
# which the merged-stderr harness cannot match — flattening of a list is
# covered by the other cases.)
use strict; use warnings;
use Mojo::Util;

# a hash element passes as a scalar
my %h = (a => "foo_bar", b => "baz_qux");
sub camelize_first { return Mojo::Util::camelize($_[0]) }
my @sorted = sort keys %h;
print "1 elem=[", camelize_first($h{$sorted[0]}), "]\n";

# nested: camelize of a trim of a flattened arg
sub nested { my @a = @_; return Mojo::Util::camelize(Mojo::Util::trim($a[0])) }
print "2 nested=[", nested("  spaced_value  "), "]\n";

# the Controller::stash delegation shape through a method — verbatim the
# real `sub stash { Mojo::Util::_stash(stash => @_) }`: @_ (the invocant
# plus the caller's args) must arrive as the call's arguments
package D342Ctrl;
sub new  { my $c = shift; return bless { stash => {} }, $c }
sub stash { Mojo::Util::_stash(stash => @_) }
package main;
my $ctrl = D342Ctrl->new;
my $ret = $ctrl->stash(flash => "msg");
print "3 set-ret-reftype=[", ref($ret), "]\n";
print "4 get=[", $ctrl->stash("flash"), "]\n";

# a list built at the call site
print "5 inline=[", Mojo::Util::camelize(("camel_case_inline")), "]\n";

# one arg that IS an array ref must NOT flatten (refs are scalars)
my $aref = ["x_y"];
print "6 aref-reftype=[", ref($aref), "]\n";