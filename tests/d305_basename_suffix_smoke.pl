# D305: File::Basename suffixes are patterns (fileparse), every suffix is tried
use strict; use warnings;
use File::Basename;
sub show { print join("|", map { defined $_ ? $_ : 'U' } @_), "\n" }
show(fileparse("/tmp/x/file.txt", qr/\.[^.]*/));
show(fileparse("/tmp/x/file.tar.gz", qr/\.[^.]*/));
show(fileparse("/tmp/x/file.tar.gz", qr/\..*/));
show(fileparse("/tmp/x/file.tar.gz", ".tar.gz"));
show(fileparse("/tmp/x/fileXtxt", ".txt"));
show(fileparse("/tmp/x/file.tar.gz", ".gz", ".tar"));
show(fileparse("/tmp/x/file.tar.gz", ".tar", ".gz"));
my @exts = (".pl", ".pm", ".t");
show(fileparse("lib/Foo/Bar.pm", @exts));
show(fileparse("lib/Foo/Bar.PM", qr/\.pm/i));
show(fileparse("README", qr/\.[^.]*/));
show(fileparse("dir/", ".txt"));
show(fileparse("a.b.c", '\.c', '\.b'));
show(fileparse("x.txt", ""));
my $n = fileparse("/a/b/c.pl", qr/\.pl/); show($n);
show(basename("/a/b/c.pl", ".pl"));
show(basename("/a/b/c.pl", ".pm", ".pl"));
show(basename("/a/b/.pl", ".pl"));
show(basename("/a/b/c.x.pl", "x.pl", ".pl"));
show(basename("/a/b/cXpl", ".pl"));
show(basename("/a/b/c.pl", qr/\.pl/));
show(basename("/a/b/c.pl", @exts));
show(basename("/a/b/"), basename("/"), basename("a"), basename("a/b//"));
show(dirname("/a/b/c.pl"), dirname("c.pl"), dirname("/a/b/"), dirname("/"));
my ($nm, $dir, $suf) = fileparse("/srv/www/index.html", qr/\.html?/);
print "$dir$nm$suf\n";
for my $f (qw(a.c b.h c.cpp d.txt)) {
    my (undef, undef, $s) = fileparse($f, qr/\.c(?:pp)?/, '\.h');
    print "$f -> '$s'\n";
}
