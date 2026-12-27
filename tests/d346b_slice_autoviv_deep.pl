# D346b deep: hash-slice lvalue assignment over undef vs existing bases and
# the _stash set-path shape.  An undef base must autovivify into a hash ref
# and take the slice; an existing hash-ref base must fill in place (not
# replace the container).  (Read-direction slice autovivification is a
# separate pre-existing divergence and is not exercised here.)
use strict;
use warnings;

# 1. undef base autovivifies and takes the slice
my $o1 = {};
my %v1 = (a => 1, b => 2, c => 3);
@{$o1->{stash}}{keys %v1} = values %v1;
print "1 reftype=[", ref($o1->{stash}), "] a=", $o1->{stash}{a},
      " b=", $o1->{stash}{b}, " c=", $o1->{stash}{c}, "\n";

# 2. existing hash-ref base fills in place (same container)
my $o2 = {};
$o2->{stash} //= {};
my $before = $o2->{stash};
my %v2 = (x => 10, y => 20);
@{$o2->{stash}}{keys %v2} = values %v2;
print "2 same-container=", ($before == $o2->{stash} ? "same" : "diff"),
      " x=", $o2->{stash}{x}, " y=", $o2->{stash}{y}, "\n";

# 3. the _stash set-path shape over a blessed-ish invocant
my $o3 = {};
sub stash_set {
    my ($object, $name, %values) = @_;
    @{$object->{$name}}{keys %values} = values %values;
    return $object;
}
my $ret = stash_set($o3, "flash", msg => "hi", code => 200);
print "3 ret-identity=", ($ret == $o3 ? "same" : "diff"),
      " msg=", $o3->{flash}{msg}, " code=", $o3->{flash}{code}, "\n";

# 4. overwrite keys on a second slice assignment to the same base
my %v4a = (k => "old");
@{$o3->{flash}}{keys %v4a} = values %v4a;
my %v4b = (k => "new", extra => 1);
@{$o3->{flash}}{keys %v4b} = values %v4b;
print "4 k=", $o3->{flash}{k}, " extra=", $o3->{flash}{extra},
      " msg-survives=", $o3->{flash}{msg}, "\n";

# 5. read-back of a slice from an existing base (no autoviv needed)
my @got = @{$o3->{flash}}{qw(msg code)};
print "5 read-back n=", scalar(@got), " vals=", join(",", @got), "\n";

# 6. undef base, slice keyed by a qw() list, values read back individually
my $o6 = {};
@{$o6->{h}}{qw(p q r)} = (1, 2, 3);
print "6 reftype=[", ref($o6->{h}), "] p=", $o6->{h}{p},
      " q=", $o6->{h}{q}, " r=", $o6->{h}{r}, "\n";

# 7. undef base, single key
my $o7 = {};
@{$o7->{one}}{qw(only)} = ("solo");
print "7 reftype=[", ref($o7->{one}), "] only=", $o7->{one}{only}, "\n";