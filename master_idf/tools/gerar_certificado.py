"""Gera o certificado TLS auto-assinado da pagina da master.

Uso (a partir da pasta master_idf):
    pip install cryptography
    python tools/gerar_certificado.py

Cria certs/servidor.crt.pem (publico, pode ir pro git) e
certs/servidor.key.pem (PRIVADO, esta no .gitignore). Os dois sao embutidos
no firmware na hora do build.

O certificado e' auto-assinado: o navegador avisa uma vez ("conexao nao
segura") e voce aceita. Pra conferir que e' o SEU certificado e nao um
intruso, compare a impressao digital SHA-256 que este script mostra com a
que o navegador exibe em "ver certificado". O enviar_ota.py ja "fixa" (pin)
este certificado automaticamente.
"""
import datetime
import hashlib
import pathlib
import sys

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID

raiz = pathlib.Path(__file__).resolve().parent.parent
pasta = raiz / "certs"
pasta.mkdir(exist_ok=True)
crt, key = pasta / "servidor.crt.pem", pasta / "servidor.key.pem"
if crt.exists() or key.exists():
    sys.exit("certs/servidor.* ja existe. Apague os dois se quiser gerar de novo.")

chave = ec.generate_private_key(ec.SECP256R1())
nome = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "master-semaforo")])
agora = datetime.datetime.now(datetime.timezone.utc)
cert = (
    x509.CertificateBuilder()
    .subject_name(nome)
    .issuer_name(nome)
    .public_key(chave.public_key())
    .serial_number(x509.random_serial_number())
    .not_valid_before(agora - datetime.timedelta(days=1))
    .not_valid_after(agora + datetime.timedelta(days=365 * 5))
    .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
    .sign(chave, hashes.SHA256())
)

crt.write_bytes(cert.public_bytes(serialization.Encoding.PEM))
key.write_bytes(
    chave.private_bytes(
        serialization.Encoding.PEM,
        serialization.PrivateFormat.PKCS8,
        serialization.NoEncryption(),
    )
)
digest = hashlib.sha256(cert.public_bytes(serialization.Encoding.DER)).hexdigest().upper()
print(f"Gerado: {crt.relative_to(raiz)} e {key.relative_to(raiz)}")
print("SHA-256:", ":".join(digest[i : i + 2] for i in range(0, len(digest), 2)))
