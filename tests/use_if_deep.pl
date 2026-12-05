#!/usr/bin/perl
# MVP #4: `use if` conditions — operators, version objects, constants,
# %Config, %ENV, file tests, defined &sub, eval { require }, short circuits,
# pragmas, import lists, and `use if` inside a module.
use lib 'tests/lib';
use strict;
use warnings;
use Config;

package P1;  use if $^O =~ /^linux$/, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package P2;  use if $^O !~ /linux/i, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package P3;  use if $^O =~ /LINUX/i, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package P4;  use if not($^O eq 'MSWin32'), 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package P5;  use if $^O eq 'darwin' ? 0 : $^O eq 'linux' ? 1 : 0, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package P6;  use if ($^O eq 'linux' and not 0), 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package P7;  use if (0 or ''), 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package main;
print "regex/ternary/low-prec: ", join("", map { $_->r } qw(P1 P2 P3 P4 P5 P6 P7)), "\n";

# perl version: $] as a number and as "$]", $^V as a version object
package V1;  use if "$]" >= 5.011, 'E::IfFlag';  sub r { defined &enabled ? 1 : 0 }
package V2;  use if $] ge 5.016, 'E::IfFlag';    sub r { defined &enabled ? 1 : 0 }
package V3;  use if $] >= 5.008_001, 'E::IfFlag'; sub r { defined &enabled ? 1 : 0 }
package V4;  use if $^V ge '5.10.0', 'E::IfFlag'; sub r { defined &enabled ? 1 : 0 }
package V5;  use if $^V >= 5.010, 'E::IfFlag';    sub r { defined &enabled ? 1 : 0 }
package V6;  use if $^V lt v5.36, 'E::IfFlag';    sub r { defined &enabled ? 1 : 0 }
package V7;  use if $^V == 5.044, 'E::IfFlag';    sub r { defined &enabled ? 1 : 0 }
package V8;  use if do { no integer; "$]" <= 5.006 }, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package main;
print "versions: ", join("", map { $_->r } qw(V1 V2 V3 V4 V5 V6 V7 V8)), "\n";

# constants, including one defined from $^O, and a module's constant
use constant DEBUG => 0;
use constant VERBOSE => 2;
use constant IS_WIN => $^O eq 'MSWin32';
package C1;  use if main::DEBUG, 'E::IfFlag';        sub r { defined &enabled ? 1 : 0 }
package C2;  use if main::VERBOSE > 1, 'E::IfFlag';  sub r { defined &enabled ? 1 : 0 }
package C3;  use if !main::IS_WIN, 'E::IfFlag';      sub r { defined &enabled ? 1 : 0 }
package main;
use if DEBUG, 'E::UnlessFlag';
print "constants: ", join("", map { $_->r } qw(C1 C2 C3)), " val=", (defined &val ? "yes" : "no"), "\n";

# %Config (the host perl's), %ENV and file tests (read when perlc compiles)
package K1;  use if $main::Config{osname} eq 'linux', 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package K2;  use if defined $main::Config{perlc_no_such_key}, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package K3;  use if exists $ENV{PATH}, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package K4;  use if $ENV{PERLC_USE_IF_NEVER_SET}, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package K5;  use if ($ENV{PERLC_USE_IF_NEVER_SET} // 0) == 0, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package K6;  use if -d '/', 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package K7;  use if -e '/perlc/no/such/path', 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package main;
print "config/env/files: ", join("", map { $_->r } qw(K1 K2 K3 K4 K5 K6 K7)), "\n";

# defined &sub (only subs compiled before the use), eval { require }
sub early { 1 }
package D1;  use if defined &main::early, 'E::IfFlag';   sub r { defined &enabled ? 1 : 0 }
package D2;  use if defined &main::late, 'E::IfFlag';    sub r { defined &enabled ? 1 : 0 }
package D3;  use if defined &DynaLoader::boot_DynaLoader, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package D4;  use if eval { require E::IfList; 1 }, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package D5;  use if !eval { require E::PerlcNoSuchModule; 1 }, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package main;
use lib 'tests/lib/E/Avail';
package D6;  use if !!eval { require UseIfAvail; 1 }, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package main;
sub late { 1 }
print "defined/require: ", join("", map { $_->r } qw(D1 D2 D3 D4 D5 D6)), "\n";

# a short-circuited operand is never evaluated
package S1;  use if $^O eq 'MSWin32' && $Win32::VERSION, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package S2;  use if $^O eq 'linux' || $Some::Thing, 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package S3;  use if "abc" lt "abd" && 10 > 9 && "10" lt "9", 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package S4;  use if (2 ** 3 == 8 && 7 % 3 == 1 && "ab" x 2 eq "abab"), 'E::IfFlag';
             sub r { defined &enabled ? 1 : 0 }
package main;
{ no warnings "once"; my $t = $Some::Thing; }
print "short-circuit/ops: ", join("", map { $_->r } qw(S1 S2 S3 S4)), "\n";

# import lists, `use if` in a sub body and in a module, use constant
use if 1, 'E::IfList', 'alpha', 'beta';
print alpha(), beta(), " gamma=", (defined &gamma ? "yes" : "no"), "\n";
sub inner { use if 1, 'E::UnlessFlag'; return val() }
print "inner=", inner(), "\n";
use E::IfDebug;
print "module: ", debug_state(), "\n";
use if 1, constant => LIMIT => 10;
print "limit=", LIMIT + 1, "\n";
use if 0, 'E::PerlcNoSuchModule';
use if "$]" >= 5.011, 'deprecate';
no if $] >= 5.017011, warnings => 'experimental::smartmatch';

# pragmas: warnings turned off and on through `no if` / `use if`
{
    no if $] >= 5.010, warnings => 'uninitialized';
    my $x;
    print "quiet=[" . $x . "]\n";
}
{
    no warnings;
    use if 1, warnings => 'uninitialized';
    my $x;
    local $SIG{__WARN__} = sub { print "warned: ", $_[0] =~ /uninitialized/ ? "uninit" : $_[0], "\n" };
    my $s = "loud=[" . $x . "]";
    print "$s\n";
}
# an empty import list imports nothing, also through `use if`
package Z1;  use E::IfFlag ();           sub r { defined &enabled ? 1 : 0 }
package Z2;  use if 1, 'E::IfFlag', ();   sub r { defined &enabled ? 1 : 0 }
package Z3;  use E::IfFlag;              sub r { defined &enabled ? 1 : 0 }
package main;
print "empty list: ", join("", map { $_->r } qw(Z1 Z2 Z3)), "\n";
print "done\n";
