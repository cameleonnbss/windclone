# Test TLS material

`server.crt` and `server.key` are a **test-only** self-signed RSA-2048
certificate for `CN=windclone.test` (SAN `IP:10.0.2.2`), used by
`tools/net/tls-server.py` so the `tls` scenario can run a real TLS 1.2 handshake
against the kernel.

The private key is published on purpose. It protects nothing: it is the key of
a server that exists for the length of one emulator run, on the host's
loopback, and the kernel does not validate a chain anyway. Do not reuse it
anywhere else.

The certificate expires on 2046-12-05. The scenario fails if the expiry it reads
back from the guest is not in the future, so a stale checkout cannot quietly
test an expired certificate.

Regenerate with:

```sh
openssl req -x509 -newkey rsa:2048 -keyout server.key -out server.crt \
    -days 7300 -nodes -subj "/CN=windclone.test" \
    -addext "subjectAltName=IP:10.0.2.2"
```
