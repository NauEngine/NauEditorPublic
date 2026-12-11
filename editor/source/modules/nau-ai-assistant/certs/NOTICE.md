# Third-party notices: ca-bundle.crt

`ca-bundle.crt` in this directory is the Mozilla CA certificate store, extracted
from curl's distribution (https://curl.se/docs/caextract.html).

License: Mozilla Public License 2.0 (MPL-2.0)
Source: https://curl.se/ca/cacert.pem (converted to ca-bundle.crt)

Used by the AI assistant module so libcurl can verify TLS certificates of LLM
API endpoints on machines without a system CA store configuration.
The file is data (root certificates), is not linked into binaries, and is
distributed alongside the editor as-is.
