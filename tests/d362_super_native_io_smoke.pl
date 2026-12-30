use strict; use warnings;
# D362 smoke: SUPER::new from a Perl subclass of a native IO class resolves
# to the native IO::File constructor and blesses into the subclass.
# Autom4te::XFile (an IO::File subclass) does exactly this; before the fix
# its SUPER::new died "Can't locate SUPER method \"new\"".
use IO::File;
package MyFile;
our @ISA = qw(IO::File);
sub new { my $c = shift; my $fh = $c->SUPER::new(@_); $fh }
package main;
my $path = "/tmp/d362_smoke.txt";
open(my $raw, ">", $path) or die; print $raw "hello\n"; close $raw;
my $fh = MyFile->new($path, "r");
print "ref=", ref($fh), "\n";
my $l = $fh->getline;
$fh->close;
print "line=$l";
unlink $path;