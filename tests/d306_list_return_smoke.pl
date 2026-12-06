# D306: `return %h` in list context, a sub call inside a package in list
# context (`sort { } f()`), and a call's list result in a list assignment.
use strict; use warnings;
sub pairs { my %e = (a => 1, b => 2); return %e; }
my %got = pairs();
print join(",", map { "$_=$got{$_}" } sort keys %got), "\n";
my $n = pairs();
print "scalar: $n\n";
package M;
sub raw { return (3, 1, 2) }
sub sorted { my @s = sort { $a <=> $b } raw(); return "@s" }
package main;
print M::sorted(), "\n";
use File::Spec;
my ($vol, $dir, $file) = File::Spec->splitpath("/x/y/z.txt");
print "[$vol][$dir][$file]\n";
