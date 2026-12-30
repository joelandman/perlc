use strict; use warnings;
# D362 deep: a Perl subclass of a native IO class reaches the native IO
# methods through the inherited dispatch (SUPER::new constructs, then the
# object is used with the native IO methods). Autom4te::XFile (IO::File) does
# this; before the fix its SUPER::new died "Can't locate SUPER method".
#
# Note: a subclass's INSTANCE-method overrides (getline/open/...) are served
# by the native IO dispatch for a PERL_FILEHANDLE object, so this test drives
# the inherited/native methods rather than overriding them.
use IO::File;
package MyFile;
our @ISA = qw(IO::File);
sub new { my $c = shift; my $fh = $c->SUPER::new(@_); $fh }
package main;
my $path = "/tmp/d362_deep.txt";

# write through a subclass object
my $w = MyFile->new($path, "w");
print "wref=", ref($w), "\n";
$w->print("alpha\n");
$w->print("beta\n");
$w->close;

# read it back line by line
my $r = MyFile->new($path, "r");
my @lines;
while (my $l = $r->getline) { push @lines, $l }
$r->close;
print "nlines=", scalar(@lines), "\n";
print "joined=", join("|", @lines), "\n";

# a no-arg SUPER::new yields an unopened, subclass-blessed object
my $o = MyFile->new;
print "oref=", ref($o), "\n";

# an empty file reads back as no lines
my $empty = "/tmp/d362_empty.txt";
open(my $e, ">", $empty) or die; close $e;
my $er = MyFile->new($empty, "r");
my @el;
while (my $l = $er->getline) { push @el, $l }
$er->close;
print "empty_n=", scalar(@el), "\n";
unlink $path, $empty;