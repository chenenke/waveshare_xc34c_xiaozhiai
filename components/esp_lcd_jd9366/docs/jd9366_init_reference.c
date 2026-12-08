static void lcd_panel_init(u32 sel)
{
    sunxi_lcd_dsi_clk_enable(sel);
    sunxi_lcd_delay_ms(10);

    /* Page 1 commands */
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x30, 0x01);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x78, 0x49, 0x61, 0x02, 0x00);
    
    /* Page 2 commands */
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x30, 0x02);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x31, 0x12);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x32, 0x08);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x33, 0x3f);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x3c, 0x04);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x3d, 0x78);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x3e, 0x43);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x3f, 0x30);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x42, 0xa2);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x43, 0xf0);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x44, 0x01);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x46, 0x17);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x49, 0xc0);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x6d, 0x30);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x6e, 0x21);
    
    /* Split 12 parameters write into multiple writes */
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x41, 0x5b, 0x5b, 0x03, 0x03);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x41, 0x5b, 0x5b, 0x02, 0x02);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x41, 0x03, 0x03, 0x03, 0x03);
    
    /* Split 11 parameters write into multiple writes */
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5a, 0x00, 0x00, 0x34, 0x34);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5a, 0x31, 0x31, 0x23, 0x23);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x5a, 0x24, 0x24, 0x23);
    
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5b, 0x23, 0x0b, 0x0b, 0x09);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5b, 0x09, 0x0f, 0x0f, 0x0d);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x5b, 0x0d, 0x06, 0x06);
    
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5c, 0x00, 0x00, 0x34, 0x34);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5c, 0x31, 0x31, 0x23, 0x23);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x5c, 0x24, 0x24, 0x23);
    
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5d, 0x23, 0x0a, 0x0a, 0x08);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5d, 0x08, 0x0e, 0x0e, 0x0c);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x5d, 0x0c, 0x05, 0x05);
    
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5e, 0x00, 0x00, 0x31, 0x31);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5e, 0x34, 0x34, 0x23, 0x23);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x5e, 0x24, 0x24, 0x23);
    
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5f, 0x23, 0x0c, 0x0c, 0x0e);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x5f, 0x0e, 0x08, 0x08, 0x0a);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x5f, 0x0a, 0x05, 0x05);
    
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x60, 0x00, 0x00, 0x31, 0x31);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x60, 0x34, 0x34, 0x23, 0x23);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x60, 0x24, 0x24, 0x23);
    
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x61, 0x23, 0x0d, 0x0d, 0x0f);
    sunxi_lcd_dsi_dcs_write_4para(sel, 0x61, 0x0f, 0x09, 0x09, 0x0b);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x61, 0x0b, 0x06, 0x06);
    
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x64, 0xff, 0xff, 0x3f);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x65, 0xff, 0xff, 0x3f);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x6f, 0x03, 0x00, 0x00);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x70, 0x03, 0x00, 0x00);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x71, 0x00, 0x00, 0x80);
    sunxi_lcd_dsi_dcs_write_3para(sel, 0x72, 0x00, 0x00, 0x00);
    
    sunxi_lcd_dsi_dcs_write_2para(sel, 0x4c, 0x22, 0x22);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x73, 0x2a);
    sunxi_lcd_dsi_dcs_write_2para(sel, 0x4e, 0x00, 0x00);
    sunxi_lcd_dsi_dcs_write_2para(sel, 0x50, 0x00, 0x00);
    sunxi_lcd_dsi_dcs_write_2para(sel, 0x55, 0xff, 0xff);
    sunxi_lcd_dsi_dcs_write_2para(sel, 0x56, 0xff, 0xff);
    sunxi_lcd_dsi_dcs_write_2para(sel, 0x57, 0x00, 0x00);
    sunxi_lcd_dsi_dcs_write_2para(sel, 0x58, 0xff, 0xff);
    sunxi_lcd_dsi_dcs_write_2para(sel, 0x66, 0xff, 0xff);
    sunxi_lcd_dsi_dcs_write_2para(sel, 0x67, 0xff, 0xff);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x4a, 0x3f);
    
    /* Page 8 commands */
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x30, 0x08);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x31, 0x65);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x33, 0x05);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x40, 0x50);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x41, 0x80);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x42, 0x1a);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x47, 0x0a);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x48, 0x0d);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x50, 0x17);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x5a, 0x20);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x5b, 0x00);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x5c, 0x53);
    
    /* MIPI 2 lane configuration */
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x5D, 0x0D);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x5F, 0x01);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x62, 0x04);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x65, 0x5f);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x73, 0x01);
    
    /* Page A commands */
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x30, 0x0a);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x32, 0xff);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x33, 0x28);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x3f, 0x53);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x40, 0x15);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x47, 0x20);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x48, 0x80);
    sunxi_lcd_dsi_dcs_write_1para(sel, 0x49, 0x03);
}