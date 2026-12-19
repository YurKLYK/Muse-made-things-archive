Noctis sprite template (35x35)

- Draw on noctis-template-140x140.png (transparent, 140x140).
- Each frame is 35x35. Columns: idle, walk1, idle, walk2.
- Rows: down, left, right, up.
- Keep feet near y=31 within each frame (yellow line in guide).
- Maximum 64 colors including transparency.
- Convert: python3 tools/png2sprite.py noctis-template-140x140.png character.ysp 35 35
