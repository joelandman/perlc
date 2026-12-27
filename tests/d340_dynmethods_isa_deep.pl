# D340 deep: the opt-in survives inheritance — a subclass of a -dispatch
# module sees the parent's _Dynamic through isa(), the two modules' ISA
# lists are independent, and re-using the module twice does not duplicate
# the entry (the real import unshifts once per use; the synthesized form
# is a single assignment).
use strict; use warnings;
use lib 'tests/lib';
use D340Mod;
use D340Mod2;

# a subclass sees the parent's _Dynamic in its ancestry
package D340Sub;
our @ISA = ('D340Mod');
package main;

my $s = bless {}, 'D340Sub';
print "1 isa-parent=", ($s->isa('D340Mod') ? 1 : 0), "\n";
print "2 isa-dyn=", ($s->isa('D340Mod::_Dynamic') ? 1 : 0), "\n";
print "3 not-dyn2=", ($s->isa('D340Mod2::_Dynamic') ? 1 : 0), "\n";

# the two modules' ISA lists are independent
print "4 mod1-only=",
  (((grep { /_Dynamic/ } @D340Mod::ISA) == 1 && !(grep { /D340Mod2/ } @D340Mod::ISA)) ? "y" : "n"), "\n";
print "5 mod2-has-own=",
  ((grep { $_ eq 'D340Mod2::_Dynamic' } @D340Mod2::ISA) ? "y" : "n"), "\n";

# a blessed instance of the -dispatch module itself
my $m = bless {}, 'D340Mod';
print "6 self-isa-dyn=", ($m->isa('D340Mod::_Dynamic') ? 1 : 0), "\n";