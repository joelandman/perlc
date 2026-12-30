# D365 deep: $" (input field separator) — every interpolation form, the
# real CPAN::Distribution `local($") = "/"` shape, nested locals, empty /
# multi-char / undef separators, sub visibility, and the non-interpolated
# %h literal (real perl leaves "%h" alone in a string).
my @a   = qw(x y z);
my $r   = \@a;
our @garr = qw(p q);

print "default=[", $", "]\n";
print "interp_default=[@a]\n";

$" = "";
print "empty=[@a]\n";
$" = "::";
print "multi=[@a]\n";
$" = undef;
print "undef=[@a]\n";
$" = " ";

print "derefbr=[@{$r}]\n";
print "atsig=[@$r]\n";
print "slice=[@a[0,2]]\n";
print "gcolon=[@::garr]\n";
print "lit=[%h]\n";

# The real CPAN::Distribution shape: local($") = "/" around a list join.
{
    local($") = "/";
    print "slash=[@a]\n";
    print "slash_deref=[@{$r}]\n";
}
print "after_local=[@a]\n";

# Nested locals plus a reassignment inside a localized block.
{
    local $" = "|";
    $" = "^";
    print "nested=[@a]\n";
    {
        local $" = "!";
        print "nested2=[@a]\n";
    }
    print "back1=[@a]\n";
}
print "after=[@a]\n";

# A sub sees the live $" (default, localized, and assigned).
sub joined { return "@a"; }
print "sub_default=[", joined(), "]\n";
{
    local $" = "-";
    print "sub_local=[", joined(), "]\n";
}
$" = ",";
print "sub_assigned=[", joined(), "]\n";
$" = " ";