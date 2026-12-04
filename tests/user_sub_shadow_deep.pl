# D299f: user subs vs native names: scalar and list context, before and
# after the definition, a package's own sub vs an import in main, and the
# List::Util keywords (sum/min/max/first/any/all/none/uniq/reduce).
use strict;
use warnings;
use List::Util qw(maxstr);
print "early: ", min(5, 2, 8), " ", uniq(1, 1, 2), "\n";
sub min { my @s = sort { $a <=> $b } @_; "min=$s[0]" }
sub uniq { my %s; my @u = grep { !$s{$_}++ } @_; return ("u", @u) }
sub any { "any" }
sub all { "all" }
sub none { "none" }
sub reduce { "reduce" }
sub shuffle { return reverse @_ }
sub dclone { "dclone" }
sub fileparse { return ("fp", @_) }
sub blessed { "blessed" }
sub is { "is(@_)" }
sub like { "like(@_)" }
sub done_testing { "dt" }
my @u = uniq(3, 3, 4);
my @sh = shuffle(1, 2, 3);
my @fp = fileparse("/a/b.c");
print "list: @u | @sh | @fp\n";
print "scalar: ", join(" ", any(), all(), none(), reduce(), dclone(), blessed(), is(1, 2),
                    like("a", "b"), done_testing()), "\n";
print "imported: ", maxstr("apple", "pear"), "\n";
package Counter;
sub max { "Counter::max" }
sub report { return max() }
package main;
print "pkg: ", Counter::report(), " ", Counter::max(), "\n";
my %h = (max => 1, sum => 2);
print "keys: ", join(",", sort keys %h), "\n";
