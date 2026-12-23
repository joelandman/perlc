package ImportFlag;
# A custom import() that consumes pragma flags and a base-class name.
# None of these are @EXPORT names — this is the Mojo::Base pattern that
# broke perlc before the custom-import bypass.
sub import {
    my ($class, @args) = @_;
    for my $a (@args) { $ImportFlag::seen{$a} = 1 if $a =~ /^\-/; }
}
sub greet { return "greeting from ImportFlag"; }
1;
