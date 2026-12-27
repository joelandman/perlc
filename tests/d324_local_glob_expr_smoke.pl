# D324: `local *{EXPR} [= VALUE]` — a computed-typeglob local
# (Mojolicious/Plugin/EPRenderer.pm:38). The assignment happens (perlc's
# typeglob model has no save/restore for computed globs — the D160
# `local $ENV{...}` precedent), so the sub is callable inside the scope.
# Only the in-scope behavior is compared: real perl restores on scope exit,
# perlc does not (a documented divergence, not tested here).
use strict; use warnings;
no strict 'refs';

{
    local *{"D324Pkg::_f"} = sub { return 42 };
    print "1 in-scope=", D324Pkg::_f(), "\n";
}