#!/usr/bin/perl
# Smoke test for Sub::Util::set_subname (Feature 3a — mojolicious
# Mojo::BaseUtil::monkey_patch path). set_subname() imports its alias into
# the *current* package (it does not survive a `package` switch), so the
# call site stays in main and installs the sub into the Class glob; the
# installed sub is then callable both directly and via OO dispatch. And
# set_subname is a passthrough: it returns its 2nd argument (the code ref)
# unchanged.
use strict;
use warnings;
use Sub::Util qw(set_subname);

no strict 'refs';
*{"Class::greet"} = set_subname("Class::greet", sub {
    my ($self, $who) = @_;
    return "hello $who";
});
use strict;

# Direct package-qualified call through the installed glob
print "plain=", Class::greet(undef, 'world'), "\n";

# OO call: $obj->greet resolves to Class::greet via the object's class
my $obj = bless({}, "Class");
print "oo=", $obj->greet('perlc'), "\n";

# set_subname is a passthrough: it returns its 2nd argument unchanged
my $code = sub { 'returned' };
my $back = set_subname("passthrough", $code);
print "passthrough=", ($back == $code ? 'same' : 'diff'), "\n";
