# D373 smoke: Exporter::export_ok_tags('all') was a hard runtime die
# ("Undefined subroutine &Exporter::export_ok_tags") — perlc's native
# Exporter had no runtime subs. It now pushes the caller package's
# %EXPORT_TAGS members onto @EXPORT_OK, matching real perl. Real-world
# trigger: /usr/bin/cpan's IO/Uncompress/RawInflate.pm:25 (MVP #11).
use Exporter;
our @EXPORT_OK = qw(a b);
our %EXPORT_TAGS = ( all => [qw(a b c)] );
Exporter::export_ok_tags('all');
print "@EXPORT_OK\n";