# D370 deep: `goto &$var` (scalar code ref) + `goto` in expression context.
# (1) statement-level `goto &$var` passes the caller's @_ through to the target.
sub target { my @a = @_; return "target:@a\n"; }
sub wrap { my $ref = \&target; goto &$ref; }
print wrap("x");

# (2) the exact Module/Load.pm load() shape: `$mod->can('import')` stored in a
#     var, then `goto &$import` as the last operand of a comma expression inside
#     an and-chain — a frame-replacement tail call of import. Before D370 this
#     was a hard parse error ("unexpected token 'goto'"), reached at runtime via
#     /usr/bin/cpan's `do LWP/UserAgent.pm`.
sub load_like {
    my $mod = shift;
    my $autoimport = 1;
    my $import;
    ((@_ or $autoimport) and (
        $import = $mod->can('import')
    ) and (
        unshift(@_, $mod),
        goto &$import
    ));
    return "loaded\n";
}
{
    package FakeMod;
    sub import { my ($class, @rest) = @_; return "import:@rest\n"; }
}
print load_like("FakeMod");

# (3) regressions — the pre-existing goto forms still work.
sub named { return "named\n"; }
sub w_named  { goto &named; }
sub w_braced { my $r = \&named; goto &{ $r }; }
print w_named();
print w_braced();