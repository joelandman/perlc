# D309: GetOptions with a qw[] spec list after the hash ref, the
# `use Getopt::Long qw(:config ...)` import, and optional `:s` values.
use strict; use warnings;
use Getopt::Long qw(:config no_ignore_case);
my %o;
@ARGV = ('-r', '-v', '5.010', 'rest');
my $ok = GetOptions(\%o, qw[ help|?! r|release:s v|version:s diff|D d ]);
print "ok=$ok ", join(",", map { "$_=[$o{$_}]" } sort keys %o), " argv=@ARGV\n";
