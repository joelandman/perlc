# D341 deep: the MRO walk under inheritance — a child method wins over
# the parent's, a dynamic (computed-glob) replacement on the PARENT is
# seen by the child, `can` walks the same chain, and ISA order decides
# between two parents.
use strict; use warnings;
no warnings 'redefine';

package Base;
sub hello  { return "Base-hello" }
sub shared { return "Base-shared" }

package Child;
our @ISA = ('Base');
sub hello { return "Child-hello" }

package main;

# dynamic replacement on the BASE: the child must see it for `shared`
no strict 'refs';
*{"Base::shared"} = sub { return "dyn-shared" };
use strict 'refs';

my $c = bless {}, 'Child';
print "1 child-hello=", $c->hello, "\n";      # Child's own wins
print "2 dyn-shared=", $c->shared, "\n";      # Base's, dynamically replaced
print "3 can-hello=", (defined $c->can('hello') ? "y" : "n"), "\n";
print "4 can-shared=", (defined $c->can('shared') ? "y" : "n"), "\n";

# a sibling package is unaffected by Base's replacement
package Sibling;
our @ISA = ('Base');
package main;
my $s = bless {}, 'Sibling';
print "5 sib-hello=", $s->hello, "\n";        # Base's hello (not replaced)
print "6 sib-shared=", $s->shared, "\n";      # the dynamic one

# ISA order: first parent wins for a method both define
package PA;
sub pick { return "PA" }
package PB;
our @ISA = ();
sub pick { return "PB" }
package Both;
our @ISA = ('PA', 'PB');
package main;
my $b = bless {}, 'Both';
print "7 order=", $b->pick, "\n";

# and the dynamic table sees the latest definition for direct calls too
print "8 direct-shared=", Base::shared(), "\n";