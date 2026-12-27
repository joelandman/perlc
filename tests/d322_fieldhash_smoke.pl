# D322: Hash::Util::FieldHash is XS-backed in real perl (weak hash keys for
# inside-out objects); perlc keeps its .pm out of the inline set (PRAGMAS)
# and provides `fieldhash` natively as a no-op. Weak keys cannot be
# replicated, but the hash must keep working as an ordinary hash — which is
# all the app's only call site (Mojo::DynamicMethods) needs. This test and
# real perl produce identical output for ordinary hash operations.
use strict; use warnings;
use Hash::Util::FieldHash qw(fieldhash);

my %h;
fieldhash %h;

$h{alpha} = 1;
$h{beta}  = 2;
print "alpha=$h{alpha} beta=$h{beta}\n";
print "count=", scalar(keys %h), "\n";
print "exists=", (exists $h{alpha} ? 1 : 0), "\n";
delete $h{alpha};
print "after-delete count=", scalar(keys %h), " beta=$h{beta}\n";
$h{gamma} = 3;
print "keys=", join(",", sort keys %h), "\n";