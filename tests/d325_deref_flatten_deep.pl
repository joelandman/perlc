# D325 deep: the deref-flatten lifetime surface — nested // chains, the
# flatten inside a sub and a list, the source hash untouched afterwards,
# and a deref of a // RHS stored in a variable first (the owned-temp ref
# shape the old freeIfOwned path corrupted).
use strict; use warnings;

my $h  = { t => { x => 1, y => 2 }, u => { z => 3 } };
my $h2 = {};

# nested // chain
my %a = ( %{ $h2->{t} // $h2->{u} // {} } );
print "1 nested=[", join(",", sort map { "$_=$a{$_}" } keys %a), "]\n";

# flatten inside a sub
sub merge {
    my ($into, $src) = @_;
    my %out = (%$into, %{ $src->{t} // {} });
    return %out;
}
my %m = merge({ base => 1 }, $h);
print "2 sub=[", join(",", sort map { "$_=$m{$_}" } keys %m), "]\n";

# the source hash is untouched by the flatten
print "3 src-intact x=", $h->{t}{x}, " y=", $h->{t}{y}, "\n";

# the // RHS stored in a variable first (owned-temp ref)
my $rhs = $h2->{t} // { fallback => 1 };
my %b = ( %{ $rhs } );
print "4 var-rhs=[", join(",", sort map { "$_=$b{$_}" } keys %b), "]\n";
print "5 rhs-alive=[", ref($rhs), "]\n";

# flatten in a list context (sub return)
sub pairs { return %{ $h->{t} // {} } }
my @p = pairs();
print "6 list=[", join(",", sort @p), "]\n";

# empty-source and empty-dest edges
my $eh = {};
my %c = ( %{ $eh } );
my %d = ( only => 1, %{ $h2->{t} // {} } );
print "7 empty-src=[", join(",", sort keys %c), "]\n";
print "8 empty-rhs=[", join(",", sort map { "$_=$d{$_}" } keys %d), "]\n";