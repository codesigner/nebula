# Meta RPC mutual TLS

Restrict the Meta RPC port (9559 by default) to the cluster and authorized
administration tools. Enable mutual TLS to require a client certificate on every
Meta RPC connection, including connections from the same host.

## Meta configuration

Use the following startup options in each `nebula-metad` configuration.

```ini
--enable_meta_ssl=true
--require_meta_mtls=true
--cert_path=/path/to/meta.crt
--key_path=/path/to/meta.key
--ca_client_path=/path/to/meta-client-ca.crt
```

Use a client CA that issues certificates only to components and tools authorized
to call Meta. Configure each client with `enable_meta_ssl=true`, its own
`cert_path` and `key_path`, and a `ca_path` that trusts the Meta server. Set
`ssl_server_SAN` to verify the server identity used by the deployment.
`enable_ssl=true` also enables Meta TLS.

Mutual TLS enforcement applies to the Meta RPC listener. The port and scope of
the HTTP and Raft listeners are configured separately. Restart Meta to
change the startup options. To rotate credentials, replace the files at their
configured paths. Thrift reloads those files and retains its active TLS context
if there is an error loading the replacement.

## 3.8 upgrade

The 3.8 default is `require_meta_mtls=false` so existing configurations can
still start. Enable `require_meta_mtls=true` on every Meta listener for the
protection described here.

1. Restrict network access first. Provision certificates and trust roots for all
   Meta clients, including deployed listeners, drainers, and administrative tools.
2. Coordinate the TLS rollout across Meta and its clients. When using the
   global `enable_ssl` switch, include Raft peers in the rollout. For clusters
   that use plaintext, schedule a maintenance window unless the
   mixed-configuration transition has been verified for that deployment.
3. Check startup, heartbeat, metadata refresh, and reconnect after Meta leader
   change. Verify that a client without a trusted certificate is rejected at
   the connection layer.
