#!/usr/bin/perl
# MVP #4: `use if COND, MODULE => ARGS` with the conditions real code uses.
# perl runs COND at BEGIN time; perlc evaluates it when it compiles.
use lib 'tests/lib';
use strict;
use warnings;

# platform and perl version
use if $^O eq 'linux', 'E::IfFlag';
use if $^O eq 'MSWin32' || $^O eq 'cygwin', 'E::UnlessFlag';
use if $] >= 5.010, 'E::IfList' => qw(alpha);
use if $] < 5.008 => 'E::IfList' => qw(beta);
use if $^V ge v5.10.0, 'E::IfList', 'gamma';

print "enabled: ", (defined &enabled ? "yes" : "no"), "\n";
print "val: ", (defined &val ? "yes" : "no"), "\n";
print "alpha: ", (defined &alpha ? "yes" : "no"), " beta: ", (defined &beta ? "yes" : "no"),
      " gamma: ", (defined &gamma ? "yes" : "no"), "\n";
print enabled(), " ", alpha(), gamma(), "\n";

# a pragma behind `no if`
no if $] >= 5.010, warnings => 'uninitialized';
my $u;
print "u=[" . $u . "]\n";
print "done\n";
