# D373 deep: Exporter::export_ok_tags forms — a single tag, multiple tags,
# the no-arg (all-keys) form, a NON-main package (the caller's package is
# what gets extended, not the invocant), and the exact RawInflate.pm shape
# (%EXPORT_TAGS merged from a parent, then export_ok_tags('all')).
# All reads are EXPLICITLY qualified (@main::EXPORT_OK etc.): real perl has
# a pre-existing, export_ok_tags-independent quirk where a BARE package
# variable after a file-scope `package T; ... package main;` switch resolves
# to the PREVIOUS package's variable — unrelated to this fix, avoided here.
use Exporter;

# (1) main package: a tag pushes its members onto @main::EXPORT_OK
our @EXPORT_OK = qw(a b);
our %EXPORT_TAGS = ( all => [qw(a b c)], basic => [qw(a)] );
Exporter::export_ok_tags('all');
print "1: @main::EXPORT_OK\n";
# (2) a second tag appends
Exporter::export_ok_tags('basic');
print "2: @main::EXPORT_OK\n";
# (3) no args = every %EXPORT_TAGS key's members. The no-arg form walks
# %EXPORT_TAGS in hash order, which differs between perl and perlc, so the
# comparison is sorted (same multiset either way).
Exporter::export_ok_tags();
print "3: ", join(",", sort @main::EXPORT_OK), "\n";

# (4) a NON-main package: the CALLER's package is extended (the invocant
#     is irrelevant in real perl — only (caller)[0] matters)
package T;
our @EXPORT_OK = qw(x);
our %EXPORT_TAGS = ( t => [qw(x y z)] );
Exporter::export_ok_tags('t');
print "4: @T::EXPORT_OK\n";
package main;
# (5) main's @EXPORT_OK is untouched by T's call. SORTED: the no-arg walk
#     in (3) appends tag members in %EXPORT_TAGS hash order, which is
#     unspecified in perl and differs between perlc builds — the multiset
#     is what matters here.
print "5: ", join(",", sort @main::EXPORT_OK), "\n";

# (6) the RawInflate shape: merge a parent tag, then export_ok_tags('all')
package R;
our @EXPORT_OK = qw(munge);
our %EXPORT_TAGS = ( core => [qw(munge)] );
$EXPORT_TAGS{all} = [ @{ $EXPORT_TAGS{core} }, @EXPORT_OK ];
Exporter::export_ok_tags('all');
print "6: @R::EXPORT_OK\n";
package main;
1;