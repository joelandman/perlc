# D300 deep: which subs `defined &` / `exists &` see, across packages,
# imports from Perl and native modules, runtime names, and code refs.
use strict;
use warnings;
use lib 'tests/lib';

package P;
use E::IfList qw(alpha gamma);
use List::Util qw(max sum first shuffle);
use POSIX qw(floor);
use Scalar::Util qw(blessed);
sub own { "own" }
print "P bare:    ", join(" ", map { $_ ? 1 : 0 } defined &alpha, defined &gamma,
    defined &beta, defined &max, defined &sum, defined &first, defined &shuffle,
    defined &floor, defined &blessed, defined &own), "\n";
print "P qual:    ", join(" ", map { $_ ? 1 : 0 } defined &P::alpha, defined &P::beta,
    defined &P::max, defined &P::floor, defined &P::ceil, defined &P::own), "\n";

package Q;
use E::IfList;             # @EXPORT is empty: imports nothing
use Data::Dumper;          # default @EXPORT: Dumper
use Carp;                  # default: croak carp confess
use File::Basename ();     # empty list: nothing
use Cwd;                   # default: cwd getcwd ...
print "Q default: ", join(" ", map { $_ ? 1 : 0 } defined &Q::alpha, defined &Q::Dumper,
    defined &Q::croak, defined &Q::confess, defined &Q::cluck, defined &Q::basename,
    defined &Q::getcwd, defined &Q::cwd), "\n";

package R;
use POSIX qw(:math_h);     # a tag
print "R tag:     ", join(" ", map { $_ ? 1 : 0 } defined &R::floor, defined &R::fmod,
    defined &R::strftime), "\n";

package main;
use POSIX ();
use List::Util ();
print "modules:   ", join(" ", map { $_ ? 1 : 0 } defined &E::IfList::beta,
    defined &POSIX::floor, defined &POSIX::strftime, defined &POSIX::no_such,
    defined &List::Util::sum, defined &Scalar::Util::blessed, defined &main::alpha,
    defined &main::floor), "\n";

# imported subs are real subs of the importing package
print "refs:      ", (\&P::alpha)->(), " ", (\&P::gamma)->(), " ", P->alpha, "\n";
print "can:       ", join(" ", map { P->can($_) ? 1 : 0 } qw(alpha gamma beta own)), "\n";
my $cr = \&{"P::alpha"};
print "by name:   ", $cr->(), "\n";

# runtime names and code refs: tested, never called
my $calls = 0;
sub counted { $calls++; 1 }
sub declared;
my @names = qw(counted main::counted declared nothere P::alpha P::max
               POSIX::floor List::Util::max E::IfList::beta P::beta);
{
    no strict 'refs';
    for my $n (@names) {
        printf "%-16s defined=%d exists=%d\n", $n,
            (defined &{$n} ? 1 : 0), (exists &{$n} ? 1 : 0);
    }
    my $s = "counted";
    print "scalar:    ", (defined &$s ? 1 : 0), (defined(&$s) ? 1 : 0), "\n";
}
my $code = \&counted;
my $anon = sub { $calls++ };
print "code refs: ", (defined &$code ? 1 : 0), (defined &$anon ? 1 : 0), "\n";
print "calls:     $calls\n";

# exists counts a forward declaration, defined does not
print "declared:  exists=", (exists &declared ? 1 : 0), " defined=",
    (defined &declared ? 1 : 0), "\n";
print "missing:   exists=", (exists &missing ? 1 : 0), " defined=",
    (defined &missing ? 1 : 0), "\n";

# defined &NAME() still calls and tests the result
sub undef_result { return undef }
print "call form: ", (defined &counted() ? 1 : 0), (defined &undef_result() ? 1 : 0),
    " calls=$calls\n";

# a hash exists is unaffected
my %h = (k => 0);
print "hash:      ", (exists $h{k} ? 1 : 0), (exists $h{z} ? 1 : 0), "\n";

# `use if defined &NAME` sees imports and native subs from earlier uses
package U;
use POSIX qw(floor);
use if defined &floor, 'E::IfList' => qw(beta);
use if defined &POSIX::ceil, 'E::IfList' => qw(gamma);
use if defined &U::no_such, 'E::IfList' => qw(alpha);
print "use if:    ", join(" ", map { $_ ? 1 : 0 } defined &U::beta, defined &U::gamma,
    defined &U::alpha), "\n";

# D302: \&name->(...) is \(&name->(...)): call name with the current @_,
# call what it returns, take a reference to the result
package main;
sub maker { my $n = @_; return sub { "n=$n args=" . scalar(@_) } }
my $r = \&maker->(1, 2);
print "arrow:     ", ref($r), " ", $$r, "\n";
sub outer { my $x = \&maker->(); return $$x }
print "forwarded: ", outer(7, 8, 9), "\n";
my $plain = (\&maker)->(5);
print "plain:     ", ref($plain), " ", $plain->(), "\n";
