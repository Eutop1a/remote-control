package main

import (
	"errors"
	"fmt"
	"net"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"sync"
	"sync/atomic"
	"time"
)

type Event struct {
	Type     string       `json:"type"`
	Time     string       `json:"time"`
	ClientID int          `json:"clientId,omitempty"`
	Message  string       `json:"message,omitempty"`
	Action   string       `json:"action,omitempty"`
	OK       bool         `json:"ok,omitempty"`
	Detail   string       `json:"detail,omitempty"`
	Output   string       `json:"output,omitempty"`
	Path     string       `json:"path,omitempty"`
	Clients  []ClientView `json:"clients,omitempty"`
}

type ClientView struct {
	ID       int    `json:"id"`
	PCName   string `json:"pcName"`
	UserName string `json:"userName"`
	IP       string `json:"ip"`
	Online   bool   `json:"online"`
	LastSeen string `json:"lastSeen"`
}

type pending struct {
	kind   string
	args   map[string]string
	result chan commandResult
}

type commandResult struct {
	ok     bool
	detail string
	output string
	path   string
}

type client struct {
	id       int
	conn     net.Conn
	msg      PCMsg
	online   bool
	writeMu  sync.Mutex
	stateMu  sync.Mutex
	active   *pending
	lastSeen atomic.Int64
}

type Server struct {
	mu            sync.RWMutex
	listener      net.Listener
	running       bool
	host          string
	port          int
	clients       map[int]*client
	nextID        int
	events        chan Event
	auditPath     string
	DownloadDir   string
	ScreenshotDir string
	UploadDir     string
	acceptDone    chan struct{}
}

func NewServer(events chan Event) *Server {
	base, _ := os.Getwd()
	return &Server{
		clients:       make(map[int]*client),
		events:        events,
		auditPath:     filepath.Join(base, "labui-audit.log"),
		DownloadDir:   filepath.Join(base, "downloads"),
		ScreenshotDir: filepath.Join(base, "screenshots"),
		UploadDir:     filepath.Join(base, "uploads"),
	}
}

func (s *Server) emit(ev Event) {
	ev.Time = time.Now().Format("15:04:05")
	select {
	case s.events <- ev:
	default:
	}
}

func (s *Server) audit(who, action string, ok bool, detail string) {
	status := "OK"
	if !ok {
		status = "FAIL"
	}
	line := fmt.Sprintf("[%s] %s | %s | %s | %s",
		time.Now().Format("2006-01-02 15:04:05.000"), who, action, status, detail)
	s.emit(Event{Type: "log", Message: line})

	f, err := os.OpenFile(s.auditPath, os.O_APPEND|os.O_CREATE|os.O_WRONLY, 0644)
	if err == nil {
		fmt.Fprintln(f, line)
		f.Close()
	}
}

func (s *Server) IsRunning() bool {
	s.mu.RLock()
	defer s.mu.RUnlock()
	return s.running
}

func (s *Server) Status() (bool, string, int) {
	s.mu.RLock()
	defer s.mu.RUnlock()
	return s.running, s.host, s.port
}

func (s *Server) Clients() []ClientView {
	s.mu.RLock()
	views := make([]ClientView, 0, len(s.clients))
	for _, c := range s.clients {
		views = append(views, ClientView{
			ID:       c.id,
			PCName:   c.msg.PCName,
			UserName: c.msg.UserName,
			IP:       c.msg.IP,
			Online:   c.online,
			LastSeen: time.Unix(c.lastSeen.Load(), 0).Format("15:04:05"),
		})
	}
	s.mu.RUnlock()
	sort.Slice(views, func(i, j int) bool { return views[i].ID < views[j].ID })
	return views
}

func (s *Server) emitClients() {
	s.emit(Event{Type: "clients", Clients: s.Clients()})
}

func (s *Server) getClient(id int) *client {
	s.mu.RLock()
	defer s.mu.RUnlock()
	return s.clients[id]
}

func (s *Server) Start(host string, port int) error {
	if port < 1 || port > 65535 {
		return errors.New("端口必须在 1-65535 之间")
	}

	s.mu.Lock()
	if s.running {
		s.mu.Unlock()
		return errors.New("服务端已在运行")
	}
	addr := net.JoinHostPort(host, strconv.Itoa(port))
	ln, err := net.Listen("tcp", addr)
	if err != nil {
		s.mu.Unlock()
		return err
	}
	if err := os.MkdirAll(s.DownloadDir, 0755); err != nil {
		ln.Close()
		s.mu.Unlock()
		return err
	}
	if err := os.MkdirAll(s.ScreenshotDir, 0755); err != nil {
		ln.Close()
		s.mu.Unlock()
		return err
	}
	if err := os.MkdirAll(s.UploadDir, 0755); err != nil {
		ln.Close()
		s.mu.Unlock()
		return err
	}

	s.listener = ln
	s.running = true
	s.host = host
	s.port = port
	s.acceptDone = make(chan struct{})
	s.mu.Unlock()

	s.audit("SERVER", "START", true, addr)
	s.emit(Event{Type: "status", Message: "running"})
	go s.acceptLoop(ln)
	return nil
}

func (s *Server) Stop() error {
	s.mu.Lock()
	if !s.running {
		s.mu.Unlock()
		return nil
	}
	s.running = false
	ln := s.listener
	s.listener = nil
	clients := make([]*client, 0, len(s.clients))
	for _, c := range s.clients {
		clients = append(clients, c)
	}
	s.mu.Unlock()

	if ln != nil {
		ln.Close()
	}
	for _, c := range clients {
		c.conn.Close()
	}
	if s.acceptDone != nil {
		<-s.acceptDone
	}

	s.mu.Lock()
	s.clients = make(map[int]*client)
	s.mu.Unlock()

	s.audit("SERVER", "STOP", true, "listener closed")
	s.emit(Event{Type: "status", Message: "stopped"})
	s.emitClients()
	return nil
}

func (s *Server) acceptLoop(ln net.Listener) {
	defer close(s.acceptDone)

	for {
		conn, err := ln.Accept()
		if err != nil {
			s.mu.RLock()
			running := s.running
			s.mu.RUnlock()
			if !running {
				return
			}
			time.Sleep(100 * time.Millisecond)
			continue
		}
		go s.handleClient(conn)
	}
}

func (s *Server) handleClient(conn net.Conn) {
	msg, err := readPCMsg(conn)
	if err != nil {
		conn.Close()
		return
	}

	s.mu.Lock()
	s.nextID++
	c := &client{id: s.nextID, conn: conn, msg: msg, online: true}
	c.lastSeen.Store(time.Now().Unix())
	s.clients[c.id] = c
	s.mu.Unlock()

	s.audit(fmt.Sprintf("client#%d", c.id), "CONNECT", true, msg.IP)
	s.emitClients()

	go s.watchHeartbeat(c)
	s.readLoop(c)
}

func (s *Server) watchHeartbeat(c *client) {
	ticker := time.NewTicker(30 * time.Second)
	defer ticker.Stop()
	for range ticker.C {
		if time.Now().Unix()-c.lastSeen.Load() > 90 {
			c.conn.Close()
			return
		}
	}
}

func (s *Server) markOffline(c *client) {
	c.conn.Close()
	s.mu.Lock()
	if s.clients[c.id] == c {
		c.online = false
	}
	s.mu.Unlock()
	s.audit(fmt.Sprintf("client#%d", c.id), "DISCONNECT", false, "connection closed")
	s.emitClients()
}

func (s *Server) readLoop(c *client) {
	defer s.markOffline(c)

	for {
		first, err := readUint32(c.conn)
		if err != nil {
			return
		}

		c.stateMu.Lock()
		active := c.active
		c.stateMu.Unlock()

		if active == nil {
			if first == packetMagic {
				c.lastSeen.Store(time.Now().Unix())
				s.emitClients()
			}
			continue
		}

		res := commandResult{}
		switch active.kind {
		case "cmd":
			ok, msg, err := parseStatus(first, c.conn)
			if err != nil {
				res.ok, res.detail = false, "读取状态失败: "+err.Error()
			} else if !ok {
				res.ok, res.detail = false, msg
			} else {
				out, err := readString(c.conn)
				if err != nil {
					res.ok, res.detail = false, "读取命令输出失败: "+err.Error()
				} else {
					res.ok, res.output, res.detail = true, out, "ok"
				}
			}

		case "upload":
			ok, msg, err := parseStatus(first, c.conn)
			if err != nil {
				res.ok, res.detail = false, "读取状态失败: "+err.Error()
			} else if !ok {
				res.ok, res.detail = false, msg
			} else {
				res.ok, res.detail = true, "ok"
			}

		case "download":
			ok, msg, err := parseStatus(first, c.conn)
			if err != nil {
				res.ok, res.detail = false, "读取状态失败: "+err.Error()
			} else if !ok {
				res.ok, res.detail = false, msg
			} else {
				name := filepath.Base(active.args["saveName"])
				if name == "." || name == "" {
					name = fmt.Sprintf("client-%d-download.bin", c.id)
				}
				path := filepath.Join(s.DownloadDir, name)
				if err := savePacketToFile(c.conn, path); err != nil {
					res.ok, res.detail = false, "保存文件失败: "+err.Error()
				} else {
					res.ok, res.path, res.detail = true, path, "ok"
				}
			}

		case "screenshot":
			ok, msg, err := parseStatus(first, c.conn)
			if err != nil {
				res.ok, res.detail = false, "读取状态失败: "+err.Error()
			} else if !ok {
				res.ok, res.detail = false, msg
			} else {
				name := fmt.Sprintf("client-%d-%d.bmp", c.id, time.Now().Unix())
				path := filepath.Join(s.ScreenshotDir, name)
				if err := savePacketToFile(c.conn, path); err != nil {
					res.ok, res.detail = false, "保存截图失败: "+err.Error()
				} else {
					res.ok, res.path, res.detail = true, path, "ok"
				}
			}

		default:
			res.ok, res.detail = false, "未知操作"
		}

		c.stateMu.Lock()
		if c.active == active {
			c.active = nil
		}
		c.stateMu.Unlock()

		select {
		case active.result <- res:
		default:
		}

		s.emit(Event{
			Type:     "command",
			ClientID: c.id,
			Action:   active.kind,
			OK:       res.ok,
			Detail:   res.detail,
			Output:   res.output,
			Path:     res.path,
		})
		s.audit(fmt.Sprintf("client#%d", c.id), active.kind, res.ok, res.detail)
	}
}

func (s *Server) Command(id int, kind string, args map[string]string) error {
	c := s.getClient(id)
	if c == nil {
		return errors.New("客户端不存在")
	}
	s.mu.RLock()
	online := c.online
	s.mu.RUnlock()
	if !online {
		return errors.New("客户端已离线")
	}

	switch kind {
	case "disconnect":
		go s.sendSimple(c, cmdSuicide, "DISCONNECT")
		return nil
	case "terminate":
		go s.sendSimple(c, cmdKill, "TERMINATE")
		return nil
	case "cmd", "upload", "download", "screenshot":
	default:
		return errors.New("未知操作")
	}

	pc := &pending{kind: kind, args: args, result: make(chan commandResult, 1)}
	c.stateMu.Lock()
	c.active = pc
	c.stateMu.Unlock()
	go s.sendCommand(c, pc)
	return nil
}

func (s *Server) sendSimple(c *client, cmd uint32, action string) {
	c.writeMu.Lock()
	err := writeUint32(c.conn, cmd)
	c.writeMu.Unlock()

	if err != nil {
		s.emit(Event{Type: "command", ClientID: c.id, Action: action, OK: false, Detail: err.Error()})
		s.audit(fmt.Sprintf("client#%d", c.id), action, false, err.Error())
		return
	}

	if action == "TERMINATE" {
		s.mu.Lock()
		c.online = false
		s.mu.Unlock()
		c.conn.Close()
	}

	detail := "session ended"
	if action == "TERMINATE" {
		detail = "client process terminated (no files deleted)"
	}
	s.emit(Event{Type: "command", ClientID: c.id, Action: action, OK: true, Detail: detail})
	s.audit(fmt.Sprintf("client#%d", c.id), action, true, detail)
}

func (s *Server) sendCommand(c *client, pc *pending) {
	c.writeMu.Lock()
	defer c.writeMu.Unlock()

	var err error
	switch pc.kind {
	case "cmd":
		err = writeUint32(c.conn, cmdRemoteCmd)
		if err == nil {
			err = writeString(c.conn, pc.args["command"])
		}
	case "upload":
		err = writeUint32(c.conn, cmdUpload)
		if err == nil {
			err = writeString(c.conn, pc.args["remotePath"])
		}
		if err == nil {
			err = sendFilePacket(c.conn, pc.args["localPath"])
		}
	case "download":
		err = writeUint32(c.conn, cmdDownload)
		if err == nil {
			err = writeString(c.conn, pc.args["remotePath"])
		}
	case "screenshot":
		err = writeUint32(c.conn, cmdScreenshot)
	}

	if err != nil {
		c.stateMu.Lock()
		if c.active == pc {
			c.active = nil
		}
		c.stateMu.Unlock()
		res := commandResult{ok: false, detail: "发送失败: " + err.Error()}
		select {
		case pc.result <- res:
		default:
		}
		s.emit(Event{Type: "command", ClientID: c.id, Action: pc.kind, OK: false, Detail: res.detail})
		s.audit(fmt.Sprintf("client#%d", c.id), pc.kind, false, res.detail)
	}
}
