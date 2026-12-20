package main

import (
	"flag"
	"fmt"
	"log"
	"net/http"
)

func main() {
	addr := flag.String("addr", "127.0.0.1:8080", "Web UI listen address")
	flag.Parse()

	events := make(chan Event, 256)
	srv := NewServer(events)
	api := &API{srv: srv}

	fmt.Printf("Lab Remote Console: http://%s\n", *addr)
	fmt.Println("Default backend listener: 127.0.0.1:65533")
	log.Fatal(http.ListenAndServe(*addr, api.Routes()))
}
