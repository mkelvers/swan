// Package sample is written to use many parts of Go.
package sample

import (
	"context"
	"errors"
	"fmt"
	str "strings"
)

const Limit = 1_000

const (
	Red Color = iota
	Green
)

/* A shape has
   an area. */
type Shape interface {
	Area() float64
	~int | ~string
}

type Color int

type Names = map[string][]*Color

type Circle[T comparable] struct {
	Radius float64 `json:"radius"`
	names  map[T]struct{}
	fmt.Stringer
}

var errEmpty = errors.New("it isn't there")

func (c *Circle[T]) Area() float64 {
	return 3.14 * c.Radius * c.Radius
}

func Map[T, U any](items []T, change func(T) U) (changed []U, err error) {
	defer func() {
		if r := recover(); r != nil {
			err = fmt.Errorf("漢字 \"%v\"\n", r)
		}
	}()

	for i, item := range items {
		if i >= Limit || item == nil {
			break
		}

		changed = append(changed, change(item))
	}

	return changed, nil
}

func run(ctx context.Context, done <-chan bool, values ...int) error {
	letters := []rune{'x', '\'', '\n', 0x1F, 0b10}
	raw := `a "raw"
string`
	total := 1.5e3 + 2i

outer:
	for {
		select {
		case <-ctx.Done():
			return ctx.Err()
		case ok := <-done:
			if !ok {
				goto end
			}
		default:
			continue outer
		}
	}

end:
	switch value := any(raw).(type) {
	case string, fmt.Stringer:
		go fmt.Println(value, letters[1:2], total)
	case nil:
		fallthrough
	default:
		return errEmpty
	}

	numbers, _ := Map[int, string](values, func(i int) string { return str.Repeat("a", i&^1) })
	circle := &Circle[string]{Radius: 2, names: make(map[string]struct{})}
	fmt.Println(numbers, circle.Area(), true != false)

	return nil
}
