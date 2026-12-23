#!/usr/bin/perl
# Feature 3b (deep): `has NAME => DEFAULT` value defaults in Mojo::Base.
#
# Exercises every default shape perlc's rewriteMojoHas must handle and that
# real Mojo::Base also accepts:
#   * no default            -> undef
#   * integer default       -> 0
#   * string default        -> 'anon'
#   * float default         -> 3.14
#   * code-ref default      -> sub { 42 }  (called once when the attr is unset)
# plus:
#   * ctor args overriding the default (int/string/float)
#   * fluent setter chaining (a setter returns its invocant)
#   * getter on an unset attribute while others are populated
#   * setting a code-default attribute to a non-coderef value, then reading it
#
# (Printing a *stored coderef* value is deliberately not exercised here: that
# hits a general perlc limitation where any coderef stringifies to empty,
# unrelated to the default-value feature.)
use strict;
use warnings;
use Mojo::Base -base;

package Widget;
use Mojo::Base -base;

has 'label';            # no default
has 'count' => 0;       # integer default
has 'name' => 'anon';   # string default
has 'pi' => 3.14;       # float default
has 'id' => sub { 42 }; # code-ref default (called when unset)

1;

package main;

my $w = Widget->new;
print "label=", ($w->label // 'undef'), "\n";
print "count=", $w->count, "\n";
print "name=", $w->name, "\n";
print "pi=", $w->pi, "\n";

# ctor args override the defaults (int/string/float)
my $w2 = Widget->new(count => 7, name => 'set', pi => 2.7);
print "count2=", $w2->count, "\n";
print "name2=", $w2->name, "\n";
print "pi2=", $w2->pi, "\n";

# code-ref default is called once when the attribute is unset
my $w3 = Widget->new;
print "id_default=", $w3->id, "\n";

# setter chaining: a setter returns its invocant
print "chain=", $w->count(5)->name, "\n";

# setter on a no-default attr, then getter
$w->label('tagged');
print "label2=", $w->label, "\n";

# set a code-default attribute to a non-coderef value, then read it back
$w->id(999);
print "id_set=", $w->id, "\n";
print "deep_done\n";
