package PlainMod;
# A plain @EXPORT_OK module — uses the real Exporter mechanism, so its
# import list MUST be validated (a bogus name is rejected at compile
# time, exactly like real Perl's Exporter). This is the "second module"
# in the deep test: plain modules must still validate after the fix.
use Exporter 'import';
our @EXPORT = ();
our @EXPORT_OK = qw(plainFunc);
sub plainFunc { return "plain-ok"; }
1;
