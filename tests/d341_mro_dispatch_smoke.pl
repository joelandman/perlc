# D341: method dispatch and `can` must agree on ONE lookup — the unified
# MRO walk (mro_lookup). A stash sub replaced by a computed-glob CODE ref
# (the dynamic-redefinition shape Mojo's monkey_patch uses) is the latest
# definition; `can` finds it through the same walk; a plain package's
# method still resolves normally. (Real perl warns "redefined" — the test
# silences it so the merged-stderr harness stays byte-identical.)
use strict; use warnings;
no warnings 'redefine';

package P;
sub greet { return "stash-greet" }

no strict 'refs';
*{"P::greet"} = sub { return "dyn-greet" };
use strict 'refs';

package main;
my $p = bless {}, 'P';
print "1 greet=", $p->greet, "\n";
print "2 can=", (defined $p->can('greet') ? "y" : "n"), "\n";

# a plain package: normal stash resolution, can agrees
package Q;
sub m { return "Q-m" }
sub gone { return "never" }

package main;
my $q = bless {}, 'Q';
print "3 qm=", $q->m, "\n";
print "4 can-m=", (defined $q->can('m') ? "y" : "n"), "\n";
print "5 can-gone=", (defined $q->can('gone') ? "y" : "n"), "\n";
print "6 can-missing=", (defined $q->can('nope') ? "y" : "n"), "\n";

# the replaced sub is also visible through the package's own call form
print "7 direct=", P::greet(), "\n";