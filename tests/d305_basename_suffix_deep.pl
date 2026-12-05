# D305: File::Basename suffix edge cases - qr flags, \z, newline, spread arrays
use strict; use warnings;
use File::Basename qw(fileparse basename);
sub show { my @v = @_; s/\n/\\n/g for @v; print join("|", @v), "\n" }
show(fileparse("/x/y.T", qr/\.t\z/i));
show(fileparse("/x/y.t\n", qr/\.t/));
show(fileparse("/x/y.t\n", qr/\.t\z/));
show(fileparse("/x/a.b", qr/(?x) \. b /));
my $exts = [qw(.c .h)];
show(fileparse("src/m.h", @$exts));
show(fileparse("src/m.c", @{$exts}[0, 1]));
show(basename("src/m.h", @$exts));
show(fileparse("/x/archive.tar.gz", qr/\.tar\.gz|\.gz/));
show(fileparse("/x/v1.2.3", qr/\.\d+/, qr/\.\d+/));
my @list = map { scalar fileparse($_, qr/\.[^.]*/) } qw(a/b.c d/e.f g);
show(@list);
