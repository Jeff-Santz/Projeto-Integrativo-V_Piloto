"""Envia o firmware (ja assinado pelo build) para a master por HTTPS.

Uso (a partir da pasta master_idf, depois de `idf.py build`):
    python tools/enviar_ota.py 192.168.0.50
    python tools/enviar_ota.py 192.168.0.50 --bin build/master_idf.bin --usuario operador

A conexao "fixa" o certificado de certs/servidor.crt.pem: se alguem no meio
do caminho apresentar outro certificado, o envio e' recusado. A senha e'
pedida no terminal (nao fica no historico).
"""
import argparse
import base64
import getpass
import http.client
import pathlib
import ssl
import sys

raiz = pathlib.Path(__file__).resolve().parent.parent

ap = argparse.ArgumentParser()
ap.add_argument("ip", help="IP da master (aparece nos eventos da pagina: 'Wi-Fi conectado, IP ...')")
ap.add_argument("--bin", default=str(raiz / "build" / "master_idf.bin"))
ap.add_argument("--usuario", default="operador")
ap.add_argument("--cert", default=str(raiz / "certs" / "servidor.crt.pem"))
args = ap.parse_args()

dados = pathlib.Path(args.bin).read_bytes()
senha = getpass.getpass(f"Senha de '{args.usuario}': ")
auth = base64.b64encode(f"{args.usuario}:{senha}".encode()).decode()

ctx = ssl.create_default_context(cafile=args.cert)  # so confia NESTE certificado
ctx.check_hostname = False  # o certificado nao tem o IP; a "fixacao" e' pelo proprio certificado
ctx.verify_mode = ssl.CERT_REQUIRED

print(f"Enviando {len(dados)} bytes para https://{args.ip}/api/ota ...")
con = http.client.HTTPSConnection(args.ip, 443, context=ctx, timeout=120)
try:
    con.request(
        "POST",
        "/api/ota",
        body=dados,
        headers={
            "Authorization": f"Basic {auth}",
            "X-Master": "1",
            "Content-Type": "application/octet-stream",
            "Content-Length": str(len(dados)),
        },
    )
    r = con.getresponse()
    corpo = r.read().decode(errors="replace")
except (ssl.SSLError, OSError) as exc:
    sys.exit(f"Falhou: {exc}")
print(r.status, r.reason, corpo)
sys.exit(0 if r.status == 200 else 1)
