# D339 deep: repeated symbolic ISA mutations (push after unshift), a
# diamond (two branches sharing a grandparent), method resolution order
# through the merged ISA, and isa() through the chain. Every mutation goes
# through the symbolic lvalue form; every lookup is a normal method call.
use strict; use warnings;

package GP;
sub gp { return "GP" }
sub which { return "GP-which" }

package L1;
our @ISA = ('GP');
sub which { return "L1-which" }

package L2;
our @ISA = ('GP');

package Root;
our @ISA = ('L1');

no strict 'refs';
push @{"Root::ISA"}, 'L2';       # Root now inherits L1 and L2 (both -> GP)
use strict 'refs';

package main;
my $r = bless {}, 'Root';
print "1 gp=", $r->gp, "\n";
print "2 which=", $r->which, "\n";          # L1 wins (first in ISA)
print "3 isaL1=", ($r->isa('L1') ? 1 : 0), "\n";
print "4 isaL2=", ($r->isa('L2') ? 1 : 0), "\n";
print "5 isaGP=", ($r->isa('GP') ? 1 : 0), "\n";

# another symbolic mutation: add a third branch
package L3;
sub three { return "L3-three" }

no strict 'refs';
push @{"Root::ISA"}, 'L3';
use strict 'refs';

my $r2 = bless {}, 'Root';
print "6 three=", $r2->three, "\n";
print "7 isaL3=", ($r2->isa('L3') ? 1 : 0), "\n";
no strict 'refs';
print "8 isa-count=", scalar(@Root::ISA), "\n";