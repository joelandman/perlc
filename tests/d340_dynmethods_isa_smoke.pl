# D340: `use Mojo::DynamicMethods -dispatch` inside an INLINED module.
# The real import() unshifts "<pkg>::_Dynamic" onto "<pkg>::ISA", but
# perlc's import() emission is gated to the main script, so an inlined
# module's opt-in never ran and _Dynamic never entered the ISA — dispatch
# could not reach the helpers Mojo::DynamicMethods registers there (the
# app died `Can't locate object method "exception_format" via package
# "Mojolicious::Controller"`). perlc now synthesizes the ISA addition at
# inline time. The observable contract: after `use D340Mod`, the package's
# @ISA contains D340Mod::_Dynamic.
use strict; use warnings;
use lib 'tests/lib';
use D340Mod;

print "1 has-dyn=",
  ((grep { $_ eq 'D340Mod::_Dynamic' } @D340Mod::ISA) ? "y" : "n"), "\n";
print "2 isa-count=", scalar(@D340Mod::ISA), "\n";

# a second module doing the same opt-in gets its own _Dynamic
use lib 'tests/lib';
use D340Mod2;
print "3 has-dyn2=",
  ((grep { $_ eq 'D340Mod2::_Dynamic' } @D340Mod2::ISA) ? "y" : "n"), "\n";

# the ISA entry is a real package name (blessing into it would work);
# just check it is not empty and not the module itself
print "4 not-self=", ((grep { $_ ne 'D340Mod' } @D340Mod::ISA) ? "y" : "n"), "\n";