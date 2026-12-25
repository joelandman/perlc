#!/usr/bin/perl
# Smoke: a sub whose LAST statement is a `state` declaration returns the
# assigned value (perl: the last expr is the return value). perlc used to
# return undef here, which broke Mojo::IOLoop's
#   sub singleton { state $loop = shift->new }
# so `Mojo::IOLoop->singleton->reactor` died with "Can't call method
# reactor on unblessed reference". `my` as the last statement already worked
# and is included as a regression check.
use strict;
use warnings;
use feature 'state';

sub a { state $x = 42 }
print a(), "\n";
print a(), "\n";              # state persists: same value again

sub b { state $s = "hi" }
print b(), "\n";

sub c { my $m = 7 }           # `my` last-stmt regression
print c(), "\n";

sub d { state $n = 5; $n++ }  # last stmt is the mutation, not the decl
print d(), "\n";
print d(), "\n";

print "done\n";