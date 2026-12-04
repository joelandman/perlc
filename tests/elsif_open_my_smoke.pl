# D299f: `elsif (open my $fh, ...)` inside a nested block, in a program
# that can catch die, failed LLVM verification (found via /usr/bin/ptar).
use strict;
use warnings;
eval { 1 };
my $path = $0;
for my $t ("-", $path, "/no/such/file/here") {
    my @src;
    if (1) {
        if ($t eq "-") {
            @src = ("dash");
        } elsif (open my $fh, "<", $t) {
            my $first = <$fh>;
            @src = ("opened", defined $first ? "line" : "empty");
            close $fh;
        } else {
            @src = ("failed");
        }
    }
    print join(",", @src), "\n";
}
