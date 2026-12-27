# D346b: a hash-slice lvalue over an UNDEF base element must autovivify.
#
#   @{$obj->{stash}}{keys %values} = values %values;
#
# When $obj->{stash} is undef, real perl autovivifies it into a hash ref and
# fills the slice.  perlc used to treat this as a no-op (the ->{stash} base
# was not resolved as an autovivifying lvalue container), so the keys were
# silently dropped.  The real shape is Mojo::Util::_stash's set path, which
# does exactly this over $object->{$name}.  (Read-direction slice
# autovivification is a separate pre-existing divergence, not covered here.)
use strict;
use warnings;

my $obj = {};
my %values = (json => 42, x => 7);
@{$obj->{stash}}{keys %values} = values %values;
print "1 exists=", (exists $obj->{stash} ? "Y" : "N");
print " json=", (defined $obj->{stash}{json} ? $obj->{stash}{json} : "U");
print " x=", (defined $obj->{stash}{x} ? $obj->{stash}{x} : "U"), "\n";

# read direction on an undef base returns the slice (count matches).  NOTE:
# real perl also autovivifies the base here (exists becomes true); perlc does
# not — a separate, pre-existing read-direction divergence, not covered here.
my $obj2 = {};
my @r = @{$obj2->{nope}}{qw(a b)};
print "2 read-undef n=", scalar(@r), "\n";