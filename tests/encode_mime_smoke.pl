# Encode::find_mime_encoding accepts MIME charset names only (D299): an
# alias like utf8 or latin1 is undef, as in perl; ->mime_name maps back.
use Encode;
for my $n ("UTF-8", "utf8", "ISO-8859-1", "latin1", "US-ASCII") {
    my $e = Encode::find_mime_encoding($n);
    print "$n => ", ($e ? $e->name . " / " . $e->mime_name : "undef"), "\n";
}
