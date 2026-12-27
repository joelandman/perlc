# D348: match state ($1..$n / $& / $` / $') is dynamically scoped in perl: a
# sub call saves it at entry and restores it at exit, so a callee's match never
# leaks to the caller and the caller's prior match survives the call (verified
# against real perl 5.44).  perlc's matches install into per-thread slots that
# every match frees/overwrites, so without save/restore a callee's match — or a
# no-group s/// that clears the captures — clobbered the caller's $1..$n / $&.
# The real shape this came from is Mojo::URL::parse: it matches the RFC-3986
# regex ($7 = query), then calls $self->path($5) -> Mojo::Path::merge -> parse,
# whose s!^/!! / s!/$!! (no-group matches) cleared the captures, so
# $self->query($7) read undef and the /q URL lost its query string.  Fixed by
# snapshotting the match state at sub entry and restoring it to the entry depth
# before every return (codegen instrumentMatchSaveRestore), and by unwinding to
# the eval's entry depth on die (runtime perl_die).  NOTE: reading %+{name} is a
# separate pre-existing perlc gap (out of scope here); this fix snapshots and
# restores %+ too, it is just not observable through %+ reads yet.
use strict;
use warnings;

sub callee_match { my $s = "xyz"; $s =~ /(y)/; return "callee[$1]" }
sub read_cap     { return "inner[$1]" }
sub strip_slash  { my $x = "/abc"; $x =~ s!^/!!; return "stripped" }

# 1. the caller's prior match survives a callee's match (no leak)
my $s = "abcdef";
$s =~ /(c)/;
print "1 before=[$1]\n";
my $r = callee_match();
print "2 call=[$r]\n";
print "3 after=[$1]\n";

# 2. a non-matching callee sees the caller's captures
print "4 inner_sees=", read_cap(), "\n";

# 3. $& is restored across the call
my $amp_before = $&;
callee_match();
my $amp_after = $&;
print "5 amp=[$amp_before][$amp_after]\n";

# 4. a copy of $1 taken before the call survives
my $copy = $1;
callee_match();
print "6 copy=[$copy] after=[$1]\n";

# 5. a no-group s/// inside a sub does not clear the caller's captures
#    (the Mojo::URL::parse shape)
my $u = "/path?q=1";
$u =~ m!^([^?#]*)(?:\?([^#]*))?!;
my $path = $1; my $query = $2;
strip_slash();
print "7 path=[$path] query=[$query]\n";