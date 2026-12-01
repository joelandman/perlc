#!/usr/bin/env perl
# Tied hashes: FETCH/STORE/EXISTS/DELETE, keys/values/each, list copy,
# clear, untie restoring the original contents. Byte-compared against perl.
use strict;
use warnings;

package CIHash;
require Tie::Hash;
our @ISA = ('Tie::StdHash');
sub STORE  { $_[0]->{ lc $_[1] } = $_[2] }
sub FETCH  { $_[0]->{ lc $_[1] } }
sub EXISTS { exists $_[0]->{ lc $_[1] } }
sub DELETE { delete $_[0]->{ lc $_[1] } }

package main;
my %h = (orig => 1);
tie %h, 'CIHash';
$h{Foo} = 1;
$h{BAR} = 2;
print "foo=$h{foo} bar=$h{Bar} exists=", (exists $h{FOO} ? 1 : 0), "\n";
print "keys=", join(",", sort keys %h), " values=", join(",", sort values %h), "\n";
$h{foo}++;
my %copy = %h;
print "copy=", join(",", map { "$_=$copy{$_}" } sort keys %copy), "\n";
print "deleted=", delete $h{BAR}, " left=", join(",", sort keys %h), "\n";
$h{Nest}{x} = 1;
$h{NEST}{y} = 2;
push @{ $h{List} }, 3, 4;
print "nested=", join(",", sort keys %{ $h{nest} }), " list=@{ $h{list} }\n";
%h = ();
print "cleared=", scalar(keys %h), "\n";
untie %h;
print "restored=", join(",", %h), "\n";
