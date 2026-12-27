# D327: push/unshift @{EXPR} where EXPR is a subscript chain
# ($a->{k}, $obj->{events}{$name}) must autovivify AND store back the
# innermost array. The generic derefTemp path derefs a missing slot to a
# throwaway empty array, so the push was lost (Mojo::EventEmitter::on's
# `push @{$self->{events}{$name}}, $cb` registered nothing).
use strict; use warnings;

my $obj = { events => {} };
push @{ $obj->{events}{click} }, "x";
push @{ $obj->{events}{click} }, "y";
unshift @{ $obj->{events}{click} }, "z";
print "1 chain=[", join(",", @{ $obj->{events}{click} }), "]\n";

# deeper chain, three levels
my $o2 = {};
push @{ $o2->{a}{b}{c} }, 1;
push @{ $o2->{a}{b}{c} }, 2;
print "2 deep-count=", scalar(@{ $o2->{a}{b}{c} }), "\n";

# unshift into a fresh chain
unshift @{ $o2->{a}{b}{d} }, "q";
print "3 unshift-fresh=[", join(",", @{ $o2->{a}{b}{d} }), "]\n";

# the innermost array is the SAME container on re-read (not a copy)
push @{ $o2->{a}{b}{c} }, 3;
print "4 re-read=[", join(",", @{ $o2->{a}{b}{c} }), "]\n";