    // Keep the existing AHB vector suite and byte-addressed oracle; insert
    // the complete real CPU path before a 32-byte native memory model.
    byte unsigned mem[0:65535], expected[0:65535];
    int ui_cycles=0,countdown=0,pending_addr=0,commands=0,reads=0,writes=0,checked=0;
    reg [31:0] rng=32'h0badf00d;
    reg native_ready=0,native_wr_ready=0,native_rv=0;
    reg [255:0] native_rd=0;
    wire native_en,native_we;
    wire [2:0] native_cmd;
    wire [28:0] native_addr;
    wire [255:0] native_wd;
    wire [31:0] native_mask;
    neo_ddr_cpu_path path(
        .clk(uclk),.rst_n(rst_n),.c_en(ce),.c_wr_en(we),.c_cmd(cmd),.c_addr(addr),
        .c_wr_data(uwd),.c_wr_mask(mask),.c_ready(cr),.c_wr_ready(wr),.c_rd_valid(rv),.c_rd_data(rd),
        .m_en(native_en),.m_wr_en(native_we),.m_cmd(native_cmd),.m_addr(native_addr),
        .m_wr_data(native_wd),.m_wr_mask(native_mask),.m_ready(native_ready),.m_wr_ready(native_wr_ready),
        .m_rd_valid(native_rv),.m_rd_data(native_rd));
    always @(negedge uclk)begin
        rng=(rng>>1)^(rng[0] ? 32'h80200003:0);
        native_ready=rst_n && rng[0];native_wr_ready=rst_n && rng[3];
    end
    always @(posedge uclk)begin
        native_rv<=0;
        if(!rst_n)countdown=0;
        else begin
            ui_cycles++;
            if(ce)begin
                if(!cr || addr[2:0]!=0 || (we && !wr))$fatal(1,"CPU UI handshake/alignment");
                commands++;
                if(cmd==0)writes++;else if(cmd==1)reads++;else $fatal(1,"Bad CPU command");
            end
            if(countdown>0)begin
                countdown--;
                if(countdown==0)begin
                    for(int j=0;j<32;j++)native_rd[j*8+:8]<=mem[(pending_addr+j)&65535];
                    native_rv<=1;
                end
            end
            if(native_en)begin
                if(!native_ready || native_addr[2:0]!=0 || (native_we && !native_wr_ready))
                    $fatal(1,"Native UI handshake/alignment");
                if(countdown!=0)$fatal(1,"More than one pending CPU read");
                if(native_cmd==0)begin
                    if(!native_we)$fatal(1,"Missing native write data");
                    for(int j=0;j<32;j++)if(!native_mask[j])mem[(native_addr*4+j)&65535]=native_wd[j*8+:8];
                end else if(native_cmd==1)begin
                    if(native_we)$fatal(1,"Native read with write data");
                    pending_addr=(native_addr*4)&65535;countdown=2+int'(rng[7:4]);
                end else $fatal(1,"Invalid native command");
            end
        end
    end
