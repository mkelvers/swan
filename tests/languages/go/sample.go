// Package main is written to use many parts of Go.
package main

import (
	"fmt"
	"math"
	str "strings"
)

const Limit = 1_000

const (
	Small = iota
	Large
)

var greeting = "漢字 é \"quoted\" \U0001F44D"

/*
A shape has

	an area.
*/
type Shape interface {
	Area() float64
}

type Circle struct {
	Name   string `json:"name"`
	Radius float64
}

func (c *Circle) Area() float64 {
	return math.Pi * c.Radius * c.Radius
}

type Number interface {
	~int | ~float64
}

func Sum[T Number](items ...T) (total T) {
	for _, item := range items {
		total += item
	}

	return total
}

func size(shape Shape) int {
	switch s := shape.(type) {
	case nil:
		return Small
	case *Circle:
		if s.Radius > 1.5e3 || s.Name == "" {
			return Large
		}
	case interface{ Close() }:
		panic(`raw "text"
over two lines`)
	}

	return Small
}

func main() {
	counts := map[rune]int{'a': 0x1F, '\n': 2}
	results := make(chan int, Limit)
	defer close(results)

	go func(values []int) {
		results <- Sum(values...)
	}([]int{1, 2, 3})

outer:
	for i := 0; ; i++ {
		select {
		case total, ok := <-results:
			fmt.Println(total, ok, i, 2i)
			break outer
		}
	}

	switch {
	case len(counts) > 1:
		fallthrough
	default:
		counts['b']++
	}

	shape := &Circle{Name: str.ToUpper("round"), Radius: 2}
	fmt.Printf("%s %.2f %d %d\n", greeting, shape.Area(), size(shape), len(counts))
}
