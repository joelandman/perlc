#!/usr/bin/perl
# Proof of center: `use Mojo::Base -base;` + has / new / getters / setters /
# fluent chaining. This is the minimal Mojo::Base contract that the
# mojolicious framework build depends on: perlc must match real perl
# byte-for-byte.
use strict;
use warnings;
use Mojo::Base -base;

package Cat;
use Mojo::Base -base;
has 'name';
has 'age';
has 'weight' => 100;   # a constant default

sub describe {
    my $self = shift;
    return sprintf('%s is %d years old, %.1f kg',
                   $self->{name}, $self->{age}, $self->{weight});
}

package main;
use Mojo::Base -strict;

my $c = Cat->new(name => 'Fluffy', weight => 120);
$c->age(3);

print "ref=", ref($c), "\n";
print "name=", $c->name, "\n";
print "age=", $c->age, "\n";
print "weight=", $c->weight, "\n";          # ctor arg wins over default
print "default=", Cat->new->weight, "\n";   # default applied when unset

# fluent chaining: a setter returns its invocant, so ->age(4)->name works.
print "chain=", $c->age(4)->name, "\n";
print "final_age=", $c->age, "\n";
print "describe=", $c->describe, "\n";
