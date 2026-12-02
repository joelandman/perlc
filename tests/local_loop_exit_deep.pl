# local restore on loop exits (D295): last/next/redo out of foreach, while,
# C-style for and bare blocks, labelled jumps out of nested loops, locals
# of hash/array elements, and a sub called inside the loop that sees the
# localized value.
use strict;
use warnings;
our ($g, %h, @a);
$g = "g0"; %h = (k => "h0"); @a = ("a0");
sub show { "$g/$h{k}/$a[0]" }

for my $i (1 .. 3) {
    local $g = "g$i"; local $h{k} = "h$i"; local $a[0] = "a$i";
    print "in loop: ", show(), "\n";
    next if $i < 2;
    last;
}
print "after foreach: ", show(), "\n";

my $n = 0;
while (1) { local $g = "while"; $n++; next if $n < 2; last }
print "after while: $g ($n)\n";

for (my $i = 0; $i < 5; $i++) { local $g = "cfor$i"; last if $i == 1 }
print "after c-for: $g\n";

{ local $g = "bare"; last; }
print "after bare block: $g\n";

OUTER: for my $i (1 .. 2) {
    local $g = "outer$i";
    for my $j (1 .. 2) {
        local $h{k} = "inner$j";
        next OUTER if $j == 1;
    }
}
print "after labelled next: ", show(), "\n";

my $tries = 0;
for my $i (1 .. 1) {
    local $g = "redo$tries";
    $tries++;
    redo if $tries < 3;
}
print "after redo: $g ($tries)\n";

sub inner_loop { for (1 .. 2) { local $g = "sub"; return show() } }
print "return from loop: ", inner_loop(), " then ", show(), "\n";
