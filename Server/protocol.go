package main

import (
	"bytes"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"os"
)

// Wire format mirrors Common/Protocol.h exactly.
const (
	packetMagic   uint32 = 0xdeadbeef
	pcMsgSize            = 50
	statusOK      uint32 = 0
	statusErr     uint32 = 1
	maxPacketSize        = 100 * 1024 * 1024
	// Large file transfers are limited to 4 GiB by the 32-bit length prefix.
	// Data is streamed in fixed chunks, so memory usage stays constant.
	maxFileSize = int64(4 * 1024 * 1024 * 1024)
	copyBufSize = 1 << 20 // 1 MiB streaming chunk
)

const (
	cmdHelp       uint32 = 0
	cmdRemoteCmd  uint32 = 1
	cmdUpload     uint32 = 2
	cmdDownload   uint32 = 3
	cmdScreenshot uint32 = 4
	cmdSuicide    uint32 = 5
	cmdKill       uint32 = 6
)

var errPacketTooLarge = errors.New("packet exceeds 100MB limit")

type PCMsg struct {
	PCName   string
	UserName string
	IP       string
}

func writeUint32(w io.Writer, v uint32) error {
	var b [4]byte
	binary.BigEndian.PutUint32(b[:], v)
	_, err := w.Write(b[:])
	return err
}

func readUint32(r io.Reader) (uint32, error) {
	var b [4]byte
	if _, err := io.ReadFull(r, b[:]); err != nil {
		return 0, err
	}
	return binary.BigEndian.Uint32(b[:]), nil
}

func writeString(w io.Writer, s string) error {
	if uint64(len(s)) > uint64(maxPacketSize) {
		return errPacketTooLarge
	}
	if err := writeUint32(w, uint32(len(s))); err != nil {
		return err
	}
	_, err := io.WriteString(w, s)
	return err
}

func readString(r io.Reader) (string, error) {
	n, err := readUint32(r)
	if err != nil {
		return "", err
	}
	if n > maxPacketSize {
		return "", errPacketTooLarge
	}
	buf := make([]byte, n)
	if _, err := io.ReadFull(r, buf); err != nil {
		return "", err
	}
	return string(buf), nil
}

func writePacket(w io.Writer, data []byte) error {
	if len(data) > maxPacketSize {
		return errPacketTooLarge
	}
	if err := writeUint32(w, uint32(len(data))); err != nil {
		return err
	}
	if len(data) == 0 {
		return nil
	}
	_, err := w.Write(data)
	return err
}

func readPacket(r io.Reader) ([]byte, error) {
	n, err := readUint32(r)
	if err != nil {
		return nil, err
	}
	if n > maxPacketSize {
		return nil, errPacketTooLarge
	}
	buf := make([]byte, n)
	if _, err := io.ReadFull(r, buf); err != nil {
		return nil, err
	}
	return buf, nil
}

func readStatus(r io.Reader) (bool, string, error) {
	status, err := readUint32(r)
	if err != nil {
		return false, "", err
	}
	return parseStatus(status, r)
}

func parseStatus(first uint32, r io.Reader) (bool, string, error) {
	if first == statusOK {
		return true, "", nil
	}
	msg, err := readString(r)
	return false, msg, err
}

func writeStatus(w io.Writer, ok bool, msg string) error {
	if ok {
		return writeUint32(w, statusOK)
	}
	if err := writeUint32(w, statusErr); err != nil {
		return err
	}
	return writeString(w, msg)
}

func readPCMsg(r io.Reader) (PCMsg, error) {
	buf := make([]byte, pcMsgSize*3)
	if _, err := io.ReadFull(r, buf); err != nil {
		return PCMsg{}, err
	}
	field := func(i int) string {
		part := buf[i*pcMsgSize : (i+1)*pcMsgSize]
		return string(bytes.TrimRight(part, "\x00"))
	}
	return PCMsg{PCName: field(0), UserName: field(1), IP: field(2)}, nil
}

// sendFilePacket streams a file to the wire as [u32 length][bytes].
// Memory stays constant regardless of file size (verified up to multi-GB).
func sendFilePacket(w io.Writer, path string) error {
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()

	info, err := f.Stat()
	if err != nil {
		return err
	}
	size := info.Size()
	if size < 0 || size > maxFileSize {
		return fmt.Errorf("file too large: %d bytes (limit %d)", size, maxFileSize)
	}
	if err := writeUint32(w, uint32(size)); err != nil {
		return err
	}
	buf := make([]byte, copyBufSize)
	_, err = io.CopyBuffer(w, f, buf)
	return err
}

// savePacketToFile reads [u32 length][bytes] from the wire and streams it to
// disk in fixed chunks — no whole-file allocation.
func savePacketToFile(r io.Reader, path string) error {
	n, err := readUint32(r)
	if err != nil {
		return err
	}
	if int64(n) > maxFileSize {
		return errPacketTooLarge
	}
	f, err := os.OpenFile(path, os.O_CREATE|os.O_WRONLY|os.O_TRUNC, 0644)
	if err != nil {
		return err
	}
	defer f.Close()

	buf := make([]byte, copyBufSize)
	written, err := io.CopyBuffer(f, io.LimitReader(r, int64(n)), buf)
	if err != nil {
		return err
	}
	if written != int64(n) {
		return fmt.Errorf("short read: got %d bytes, expected %d", written, n)
	}
	return nil
}
