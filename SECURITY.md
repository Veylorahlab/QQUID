# Security Policy

## Supported Versions

The `master` branch is maintained. Versions 1.1.2, 1.1.1 and 1.1.0 are supported.

| Version | Supported |
|---------|-----------|
| `master` | Yes, development branch |
| v1.1.2 | Yes |
| v1.1.1 | Yes |
| v1.1.0 | Yes |
| v1.0.0rc4 | Release candidate (testing only) |

## Reporting a Vulnerability

**Do not open a public issue for security vulnerabilities.**

### Preferred: GitHub Private Vulnerability Reporting

Use GitHub's built-in private vulnerability reporting:

1. Go to the [Security tab](https://github.com/Veylorahlab/QQUID/security)
2. Click "Report a vulnerability"
3. Fill in the details

This is the fastest way to reach us and keeps the report confidential.

### Alternative: Encrypted Email

Send an email to **falcon1023@proton.me** (not for general support).

Proton Mail provides post-quantum encrypted email (ML-KEM + X25519).
If you are also using Proton Mail, end-to-end PQ encryption is automatic.

## What to Include

- Description of the vulnerability
- Steps to reproduce
- Affected version(s)
- Potential impact assessment
- Suggested fix (if any)

## Response Timeline

- **Acknowledgement**: within 48 hours
- **Initial assessment**: within 7 days
- **Fix and disclosure**: coordinated with the reporter

## Scope

This policy covers the Quidpay node software (`quidpayd`, `quidpay-qt`,
`quidpay-cli`, `quidpay-wallet`, `quidpay-tx`, `quidpay-util`), including:

- Post-quantum signature schemes (Falcon-512/1024, ML-DSA-44/65/87)
- PQHD wallet key derivation
- Hybrid ML-KEM-1024 and X25519 P2P transport encryption
- Consensus and validation logic
- RPC interface
