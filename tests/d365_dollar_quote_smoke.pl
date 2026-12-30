# D365 smoke: $" (input field separator) — default value, read, assignment,
# local, and @arr string interpolation using it as the join separator.
my @a = qw(x y z);
print "default=[", $", "]\n";
$" = ",";
print "assigned=[", $", "]\n";
{
    local $" = "-";
    print "local=[", $", "]\n";
    print "interp_local=[@a]\n";
}
print "restored=[", $", "]\n";
print "interp_assigned=[@a]\n";