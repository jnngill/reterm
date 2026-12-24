// A small SSH and telnet server for the tests, on 127.0.0.1 only. Everything in it is made up.
//
//	sshd HOSTKEY SSHPORT TELNETPORT [AUTHORIZED.pub]
//
// Users: joe (password "secret"), kim (keyboard-interactive, code 1234), key (public key), open (nothing).
// The "shell" says what terminal it got, echoes lines, and knows a few words.
package main

import (
	"bytes"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/x509"
	"encoding/pem"
	"fmt"
	"io"
	"net"
	"os"
	"os/exec"
	"strings"

	"golang.org/x/crypto/ssh"
)

func hostKey(path string) ssh.Signer {
	data, err := os.ReadFile(path)
	if err != nil {
		k, _ := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
		der, _ := x509.MarshalECPrivateKey(k)
		data = pem.EncodeToMemory(&pem.Block{Type: "EC PRIVATE KEY", Bytes: der})
		os.WriteFile(path, data, 0600)
	}
	s, err := ssh.ParsePrivateKey(data)
	if err != nil {
		panic(err)
	}
	return s
}

func shell(c io.ReadWriter, hello string) {
	fmt.Fprintf(c, "%s\r\n$ ", hello)
	var line []byte
	b := make([]byte, 1)
	for {
		if _, err := c.Read(b); err != nil {
			return
		}
		if b[0] != '\r' {
			line = append(line, b[0])
			c.Write(b)
			continue
		}
		s := string(line)
		line = nil
		c.Write([]byte("\r\n"))
		switch {
		case s == "exit":
			fmt.Fprint(c, "bye\r\n")
			return
		case s == "utf8":
			fmt.Fprint(c, "\u2554\u2550\u2557 \u00e9\u00fc \u2502")
		case s == "flood":
			c.Write(bytes.Repeat([]byte("0123456789abcdefghijklmnopqrstuvwxyz\r\n"), 20000))
			fmt.Fprint(c, "FLOOD DONE")
		case s == "bytes":
			for i := 0; i < 256; i++ {
				if i != 27 && i != 12 && i != 7 {
					c.Write([]byte{byte(i)})
				}
			}
		case strings.HasPrefix(s, "sz ") || s == "rz":
			f := strings.Fields(s)
			p := exec.Command(os.Getenv("LRZSZ")+f[0]+".exe", append([]string{"-b"}, f[1:]...)...)
			p.Dir = os.Getenv("SHARED")
			in, _ := p.StdinPipe()
			p.Stdout = c
			p.Start()
			done := make(chan bool)
			go func() { p.Wait(); close(done) }()
			pump(c, in, done)
			fmt.Fprint(c, "\r\nTRANSFER OVER")
		default:
			fmt.Fprintf(c, "you said %q", s)
		}
		fmt.Fprint(c, "\r\n$ ")
	}
}

// pump gives the program what arrives until it ends; the read that is then still
// open takes the next key, which the test sends for that.
func pump(c io.Reader, in io.WriteCloser, done chan bool) {
	b := make([]byte, 32768)
	for {
		n, err := c.Read(b)
		if n > 0 {
			in.Write(b[:n])
		}
		select {
		case <-done:
			return
		default:
		}
		if err != nil {
			in.Close()
			return
		}
	}
}

func serveSSH(n net.Conn, cfg *ssh.ServerConfig) {
	conn, chans, reqs, err := ssh.NewServerConn(n, cfg)
	if err != nil {
		fmt.Println("ssh refused:", err)
		return
	}
	defer conn.Close()
	fmt.Println("ssh login", conn.User(), string(conn.ClientVersion()))
	go ssh.DiscardRequests(reqs)
	for nc := range chans {
		ch, rq, _ := nc.Accept()
		var term string
		for r := range rq {
			switch r.Type {
			case "pty-req":
				var p struct {
					Term       string
					C, R, W, H uint32
					Modes      string
				}
				ssh.Unmarshal(r.Payload, &p)
				term = fmt.Sprintf("term %s %dx%d", p.Term, p.C, p.R)
				r.Reply(true, nil)
			case "window-change":
				var p struct{ C, R, W, H uint32 }
				ssh.Unmarshal(r.Payload, &p)
				fmt.Fprintf(ch, "\r\nnow %dx%d\r\n", p.C, p.R)
			case "shell":
				r.Reply(true, nil)
				go func() {
					shell(ch, "Welcome "+conn.User()+", "+term)
					ch.SendRequest("exit-status", false, []byte{0, 0, 0, 0})
					ch.Close()
				}()
			default:
				r.Reply(false, nil)
			}
		}
	}
}

// telnet is a server that negotiates: it asks for terminal type and size.
type telnet struct {
	c    net.Conn
	seen strings.Builder
}

func (t *telnet) Write(p []byte) (int, error) {
	_, err := t.c.Write(bytes.ReplaceAll(p, []byte{255}, []byte{255, 255}))
	return len(p), err
}

func (t *telnet) raw() byte {
	var b [1]byte
	if _, err := io.ReadFull(t.c, b[:]); err != nil {
		panic(err)
	}
	return b[0]
}

func (t *telnet) Read(p []byte) (int, error) {
	for {
		b := t.raw()
		if b != 255 {
			p[0] = b
			return 1, nil
		}
		switch b = t.raw(); b {
		case 255:
			p[0] = 255
			return 1, nil
		case 250:
			var sb []byte
			for {
				x := t.raw()
				if x == 255 {
					if x = t.raw(); x == 240 {
						break
					}
				}
				sb = append(sb, x)
			}
			fmt.Printf("telnet sub %q\n", sb)
			if sb[0] == 24 {
				fmt.Fprintf(t, "type %s ", sb[2:])
			} else if sb[0] == 31 && len(sb) == 5 {
				fmt.Fprintf(t, "size %dx%d ", int(sb[1])<<8|int(sb[2]), int(sb[3])<<8|int(sb[4]))
			}
		default:
			o := t.raw()
			fmt.Println("telnet option", b, o)
			switch {
			case b == 251 && o == 0:
				t.c.Write([]byte{255, 253, 0})
			case b == 253 && o == 0:
				t.c.Write([]byte{255, 251, 0})
			case b == 251 && o == 24:
				t.c.Write([]byte{255, 250, 24, 1, 255, 240})
			}
		}
	}
}

func main() {
	cfg := &ssh.ServerConfig{
		PasswordCallback: func(c ssh.ConnMetadata, p []byte) (*ssh.Permissions, error) {
			fmt.Println("password tried for", c.User())
			if c.User() == "joe" && string(p) == "secret" {
				return nil, nil
			}
			return nil, fmt.Errorf("no")
		},
		KeyboardInteractiveCallback: func(c ssh.ConnMetadata, ask ssh.KeyboardInteractiveChallenge) (*ssh.Permissions, error) {
			if c.User() != "kim" {
				return nil, fmt.Errorf("no")
			}
			a, err := ask("", "", []string{"Code: "}, []bool{false})
			if err == nil && len(a) == 1 && a[0] == "1234" {
				return nil, nil
			}
			return nil, fmt.Errorf("no")
		},
		PublicKeyCallback: func(c ssh.ConnMetadata, k ssh.PublicKey) (*ssh.Permissions, error) {
			if len(os.Args) > 4 && c.User() == "key" {
				pub, err := os.ReadFile(os.Args[4])
				if err == nil {
					want, _, _, _, _ := ssh.ParseAuthorizedKey(pub)
					if bytes.Equal(want.Marshal(), k.Marshal()) {
						return nil, nil
					}
				}
			}
			return nil, fmt.Errorf("no")
		},
		NoClientAuth: true,
		NoClientAuthCallback: func(c ssh.ConnMetadata) (*ssh.Permissions, error) {
			if c.User() == "open" {
				return nil, nil
			}
			return nil, fmt.Errorf("no")
		},
	}
	key := hostKey(os.Args[1])
	cfg.AddHostKey(key)
	fmt.Println("fingerprint", ssh.FingerprintSHA256(key.PublicKey()))
	s, err := net.Listen("tcp", "127.0.0.1:"+os.Args[2])
	if err != nil {
		panic(err)
	}
	t, err := net.Listen("tcp", "127.0.0.1:"+os.Args[3])
	if err != nil {
		panic(err)
	}
	go func() {
		for {
			if c, err := t.Accept(); err == nil {
				go func() {
					defer func() { recover(); c.Close(); fmt.Println("telnet over") }()
					c.Write([]byte{255, 253, 24, 255, 253, 31, 255, 251, 1, 255, 251, 3})
					shell(&telnet{c: c}, "Telnet here")
				}()
			}
		}
	}()
	for {
		if c, err := s.Accept(); err == nil {
			go serveSSH(c, cfg)
		}
	}
}
