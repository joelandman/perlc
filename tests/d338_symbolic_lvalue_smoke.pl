# D338: a symbolic array-deref lvalue target — push/unshift onto
# `@{"$name"}`. The target is a variable NAME, not a value: the runtime
# resolves it to the package variable's container (perl_array_deref_target)
# and the push writes through to it. (Symbolic READS of @{"$name"} and
# whole-container symbolic assigns are still open; this test writes
# through the symbolic form and reads back the underlying named variable.)
use strict; use warnings;
no strict 'refs';        # the whole test writes through @{"$name"} forms
no warnings 'once';      # the named read-backs each touch a var once

my $name = "items";
push @{"$name"}, "a";
push @{"$name"}, "b";
unshift @{"$name"}, "z";
print "1 named-read=[", join(",", @main::items), "]\n";
print "2 count=", scalar(@main::items), "\n";

# a fresh name through a variable
my $other = "more";
push @{"$other"}, 1;
push @{"$other"}, 2;
print "3 other=[", join(",", @main::more), "]\n";

# qualified symbolic target
my $q = "D338Pkg::data";
push @{"$q"}, "q1";
push @{"$q"}, "q2";
print "4 qual=[", join(",", @D338Pkg::data), "]\n";

# push a list through the symbolic form
my $multi = "batch";
push @{"$multi"}, ("m1", "m2", "m3");
print "5 list=[", join(",", @main::batch), "]\n";

# unshift a list
my $pre = "prefixed";
unshift @{"$pre"}, ("p1", "p0");
push @{"$pre"}, "last";
print "6 pre=[", join(",", @main::prefixed), "]\n";