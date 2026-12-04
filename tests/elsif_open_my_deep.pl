# D299f: open my $fh in elsif conditions: nested blocks, a sub (emitted
# twice for the known-arity variant), several elsifs, a compound
# condition, the handle used after the if, and die out of a branch.
use strict;
use warnings;
my $self = $0;
sub classify {
    my ($t) = @_;
    my $r = "none";
    if (defined $t) {
        if ($t eq "") {
            $r = "empty";
        } elsif ($t =~ /^\d+$/) {
            $r = "number";
        } elsif (open my $fh, "<", $t) {
            my $n = 0;
            while (my $l = <$fh>) { $n++ }
            $r = $n > 0 ? "file" : "emptyfile";
        } elsif (open(my $g, "<", "$t.missing") && 1) {
            $r = "never";
        } else {
            $r = "unopenable";
        }
    }
    return $r;
}
print classify($_), "\n" for ("", "42", $self, "/no/such", undef);
my @got;
for my $round (1 .. 3) {
    my $ok = eval {
        if ($round == 1) {
            push @got, "one";
        } elsif (open my $fh, "<", $self) {
            die "boom $round\n" if $round == 3;
            push @got, "two";
        }
        1;
    };
    push @got, $ok ? "ok" : "err:$@";
}
chomp @got;
print join("|", @got), "\n";
