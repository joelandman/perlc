# A named sub defined inside another sub's body sees the outer sub's
# lexicals (D299). As in perl, it binds their FIRST instance ("will not
# stay shared"): later calls of the outer sub get fresh variables.
no warnings;
sub counter {
    my $n = 0;
    sub bump { return ++$n }
    return bump() + bump();
}
print counter(), " ", counter(), " ", bump(), "\n";
sub outer { my @l = @_; my %h = (k => scalar @_); sub peek { "@l/$h{k}" } peek() }
print outer(1, 2), " ", outer(3), " ", peek(), "\n";
