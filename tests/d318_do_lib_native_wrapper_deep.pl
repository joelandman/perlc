use strict;
use warnings;

# D318 regression (deep): the `do FILE` return-value fix for modules whose
# native-code-value wrapper subs used to be appended after the file's `1;`.
# A file-scope code value, a code value taken inside a sub body, and several
# code values in one module must each still return their trailing `1;`.

my $dir = "/tmp/d318_deep_$$";
mkdir $dir unless -d $dir;

sub w {
    my ($name, $body) = @_;
    my $path = "$dir/$name.pm";
    open my $fh, '>', $path or die "open $path: $!";
    print {$fh} $body;
    close $fh;
    return $path;
}

my $p1 = w("D318A", <<'PM');
package D318A;
use POSIX qw(floor);
my $c = \&POSIX::floor;
1;
PM

my $p2 = w("D318B", <<'PM');
package D318B;
use POSIX qw(ceil);
sub grab { my $c = \&POSIX::ceil; return $c; }
1;
PM

my $p3 = w("D318C", <<'PM');
package D318C;
use POSIX qw(floor ceil);
my $a = \&POSIX::floor;
my $b = \&POSIX::ceil;
1;
PM

my $r1 = do $p1;
my $r2 = do $p2;
my $r3 = do $p3;
print "A=", (defined $r1 ? $r1 : "UNDEF"), "\n";
print "B=", (defined $r2 ? $r2 : "UNDEF"), "\n";
print "C=", (defined $r3 ? $r3 : "UNDEF"), "\n";
print "err=[$@]\n" if $@;

unlink $p1, $p2, $p3;
rmdir $dir;