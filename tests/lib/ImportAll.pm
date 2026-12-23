package ImportAll;
use Exporter 'import';
our @EXPORT = qw(defaultFunc);
our @EXPORT_OK = qw(tagged);
sub import {
    my ($class, @args) = @_;
    # custom import(): consume pragma flags / a base-class name. None of
    # these are @EXPORT names — the Mojo::Base pattern that broke perlc
    # before the custom-import bypass.
    for my $a (@args) { $ImportAll::seen{$a} = 1; }
}
sub defaultFunc { return "default"; }
sub tagged       { return "tagged"; }
1;
